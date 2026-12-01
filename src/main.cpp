
#include "protocol.hpp"
#include "stages.hpp"

#include <cerrno>
#include <charconv>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>

namespace {

constexpr std::size_t DEFAULT_WINDOW_SIZE = 44100;
constexpr unsigned DEFAULT_WORKER_LIMIT = 4;

struct Pipes {
    int p1[2] = {-1, -1};
    int p2[2] = {-1, -1};
    int p3[2] = {-1, -1};
    int p4[2] = {-1, -1};
};

void close_fd(int& fd) {
    if (fd >= 0) {
        ::close(fd);
        fd = -1;
    }
}

void close_all(Pipes& p) {
    close_fd(p.p1[0]);
    close_fd(p.p1[1]);
    close_fd(p.p2[0]);
    close_fd(p.p2[1]);
    close_fd(p.p3[0]);
    close_fd(p.p3[1]);
    close_fd(p.p4[0]);
    close_fd(p.p4[1]);
}

bool create_pipes(Pipes& p) {
    if (::pipe(p.p1) == -1) return false;
    if (::pipe(p.p2) == -1) return false;
    if (::pipe(p.p3) == -1) return false;
    if (::pipe(p.p4) == -1) return false;

    return true;
}

bool parse_unsigned(
    const char* text,
    std::uint64_t& value
) {
    if (text == nullptr || *text == '\0') {
        return false;
    }

    const char* end = text + std::strlen(text);

    auto result = std::from_chars(text, end, value);

    return result.ec == std::errc{} && result.ptr == end;
}

bool parse_arguments(
    int argc,
    char* argv[],
    std::string& input_path,
    std::size_t& window_size,
    unsigned& worker_limit
) {
    if (argc < 2 || argc > 4) {
        return false;
    }

    input_path = argv[1];

    if (input_path.empty()) {
        return false;
    }

    window_size = DEFAULT_WINDOW_SIZE;
    worker_limit = DEFAULT_WORKER_LIMIT;

    if (argc >= 3) {
        std::uint64_t value;

        if (!parse_unsigned(argv[2], value) ||
            value < 2 || value > 44100) {
            return false;
        }

        window_size = static_cast<std::size_t>(value);
    }

    if (argc == 4) {
        std::uint64_t value;

        if (!parse_unsigned(argv[3], value) ||
            value < 1 || value > 4) {
            return false;
        }

        worker_limit = static_cast<unsigned>(value);
    }

    return true;
}

pid_t spawn_stage1(Pipes& p) {
    pid_t pid = ::fork();

    if (pid != 0) {
        return pid;
    }

    close_fd(p.p1[1]);

    close_fd(p.p2[0]);

    close_fd(p.p3[0]);
    close_fd(p.p3[1]);

    close_fd(p.p4[0]);
    close_fd(p.p4[1]);

    int result = run_stage1(p.p1[0], p.p2[1]);

    close_fd(p.p1[0]);
    close_fd(p.p2[1]);

    ::_exit(result == 0 ? 0 : 1);
}

pid_t spawn_stage2(Pipes& p) {
    pid_t pid = ::fork();

    if (pid != 0) {
        return pid;
    }

    close_fd(p.p1[0]);
    close_fd(p.p1[1]);

    close_fd(p.p2[1]);

    close_fd(p.p3[0]);

    close_fd(p.p4[0]);
    close_fd(p.p4[1]);

    int result = run_stage2(p.p2[0], p.p3[1]);

    close_fd(p.p2[0]);
    close_fd(p.p3[1]);

    ::_exit(result == 0 ? 0 : 1);
}

pid_t spawn_stage3(
    Pipes& p,
    std::size_t window_size,
    unsigned worker_limit
) {
    pid_t pid = ::fork();

    if (pid != 0) {
        return pid;
    }

    close_fd(p.p1[0]);
    close_fd(p.p1[1]);

    close_fd(p.p2[0]);
    close_fd(p.p2[1]);

    close_fd(p.p3[1]);

    close_fd(p.p4[0]);

    int result = run_stage3(
        p.p3[0],
        p.p4[1],
        window_size,
        worker_limit
    );

    close_fd(p.p3[0]);
    close_fd(p.p4[1]);

    ::_exit(result == 0 ? 0 : 1);
}

bool send_input_path(int fd, const std::string& path) {
    std::vector<std::uint8_t> payload;

    protocol::append_string(payload, path);

    std::string error;

    if (!protocol::send_message(
            fd,
            protocol::MessageType::PATH,
            payload,
            &error)) {
        std::fprintf(
            stderr,
            "Failed to send input path: %s\n",
            error.c_str()
        );
        return false;
    }

    return true;
}

bool parse_error_message(
    const std::vector<std::uint8_t>& payload,
    std::string& description
) {
    std::size_t offset = 0;
    std::uint32_t error_code = 0;

    if (!protocol::read_u32(payload, offset, error_code)) {
        return false;
    }

    if (!protocol::read_string(payload, offset, description)) {
        return false;
    }

    if (offset != payload.size()) {
        return false;
    }

    description =
        "Stage error " + std::to_string(error_code) +
        ": " + description;

    return true;
}

bool write_row_result(
    FILE* output,
    const protocol::Message& message,
    std::uint64_t expected_sequence,
    std::size_t window_size
) {
    std::size_t offset = 0;

    std::uint64_t sequence = 0;
    std::uint64_t chunk_count = 0;

    if (!protocol::read_u64(
            message.payload, offset, sequence) ||
        !protocol::read_u64(
            message.payload, offset, chunk_count)) {
        return false;
    }

    if (sequence != expected_sequence) {
        return false;
    }

    if (std::fprintf(
            output,
            "ROW %llu %llu\n",
            static_cast<unsigned long long>(sequence),
            static_cast<unsigned long long>(chunk_count)
        ) < 0) {
        return false;
    }

    for (std::uint64_t i = 0; i < chunk_count; ++i) {
        std::uint64_t chunk_id = 0;
        std::uint64_t count = 0;

        if (!protocol::read_u64(
                message.payload, offset, chunk_id) ||
            !protocol::read_u64(
                message.payload, offset, count)) {
            return false;
        }

        if (chunk_id != i || count != window_size) {
            return false;
        }

        if (std::fprintf(
                output,
                "CHUNK %llu",
                static_cast<unsigned long long>(chunk_id)
            ) < 0) {
            return false;
        }

        for (std::uint64_t j = 0; j < count; ++j) {
            double value;

            if (!protocol::read_double(
                    message.payload, offset, value)) {
                return false;
            }

            if (std::fprintf(output, " %.6f", value) < 0) {
                return false;
            }
        }

        if (std::fputc('\n', output) == EOF) {
            return false;
        }
    }

    return offset == message.payload.size();
}

bool wait_for_child(pid_t pid, int& status) {
    while (true) {
        pid_t result = ::waitpid(pid, &status, 0);

        if (result == pid) {
            return true;
        }

        if (result == -1 && errno == EINTR) {
            continue;
        }

        return false;
    }
}

bool child_succeeded(int status) {
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

void terminate_children(const std::vector<pid_t>& children) {
    for (pid_t pid : children) {
        if (pid > 0) {
            ::kill(pid, SIGTERM);
        }
    }

    for (pid_t pid : children) {
        if (pid > 0) {
            int status;
            wait_for_child(pid, status);
        }
    }
}

} // namespace

int main(int argc, char* argv[]) {
    // Prevent broken pipes from terminating MAIN.
    struct sigaction action{};
    action.sa_handler = SIG_IGN;
    sigemptyset(&action.sa_mask);
    action.sa_flags = 0;

    if (::sigaction(SIGPIPE, &action, nullptr) == -1) {
        std::perror("sigaction");
        return 1;
    }

    std::string input_path;
    std::size_t window_size;
    unsigned worker_limit;

    if (!parse_arguments(
            argc,
            argv,
            input_path,
            window_size,
            worker_limit)) {
        std::fprintf(
            stderr,
            "Usage: %s <input_file> [W] [C]\n"
            "W must be between 2 and 44100.\n"
            "C must be between 1 and 4.\n",
            argv[0]
        );
        return 1;
    }

    // Create a temporary output file in the current directory.
    char temp_path[] = "output.txt.tmp.XXXXXX";

    int temp_fd = ::mkstemp(temp_path);

    if (temp_fd == -1) {
        std::perror("mkstemp");
        return 1;
    }

    FILE* output = ::fdopen(temp_fd, "w");

    if (output == nullptr) {
        std::perror("fdopen");
        ::close(temp_fd);
        ::unlink(temp_path);
        return 1;
    }

    Pipes pipes;

    if (!create_pipes(pipes)) {
        std::perror("pipe");
        close_all(pipes);
        std::fclose(output);
        ::unlink(temp_path);
        return 1;
    }

    std::vector<pid_t> children;

    pid_t s1 = spawn_stage1(pipes);

    if (s1 == -1) {
        std::perror("fork Stage 1");
        close_all(pipes);
        std::fclose(output);
        ::unlink(temp_path);
        return 1;
    }

    children.push_back(s1);

    pid_t s2 = spawn_stage2(pipes);

    if (s2 == -1) {
        std::perror("fork Stage 2");
        close_all(pipes);
        terminate_children(children);
        std::fclose(output);
        ::unlink(temp_path);
        return 1;
    }

    children.push_back(s2);

    pid_t s3 = spawn_stage3(
        pipes,
        window_size,
        worker_limit
    );

    if (s3 == -1) {
        std::perror("fork Stage 3");
        close_all(pipes);
        terminate_children(children);
        std::fclose(output);
        ::unlink(temp_path);
        return 1;
    }

    children.push_back(s3);

    // MAIN only writes to P1 and reads from P4.
    close_fd(pipes.p1[0]);

    close_fd(pipes.p2[0]);
    close_fd(pipes.p2[1]);

    close_fd(pipes.p3[0]);
    close_fd(pipes.p3[1]);

    close_fd(pipes.p4[1]);

    bool success = true;
    bool received_end = false;
    std::uint64_t expected_sequence = 0;
    std::uint64_t reported_rows = 0;

    if (!send_input_path(pipes.p1[1], input_path)) {
        success = false;
    }

    close_fd(pipes.p1[1]);

    while (success && !received_end) {
        protocol::Message message;
        std::string error;

        protocol::ReceiveStatus status =
            protocol::receive_message(
                pipes.p4[0],
                message,
                &error
            );

        if (status == protocol::ReceiveStatus::CLEAN_EOF) {
            std::fprintf(
                stderr,
                "Unexpected EOF before END message\n"
            );
            success = false;
            break;
        }

        if (status == protocol::ReceiveStatus::ERROR) {
            std::fprintf(
                stderr,
                "IPC receive error: %s\n",
                error.c_str()
            );
            success = false;
            break;
        }

        if (message.type == protocol::MessageType::ROW_RESULT) {
            if (!write_row_result(
                    output,
                    message,
                    expected_sequence,
                    window_size)) {
                std::fprintf(
                    stderr,
                    "Invalid ROW_RESULT message\n"
                );
                success = false;
                break;
            }

            ++expected_sequence;
        }
        else if (message.type == protocol::MessageType::END) {
            std::size_t offset = 0;

            if (!protocol::read_u64(
                    message.payload,
                    offset,
                    reported_rows) ||
                offset != message.payload.size() ||
                reported_rows != expected_sequence) {
                std::fprintf(
                    stderr,
                    "Invalid END message or row count mismatch\n"
                );
                success = false;
                break;
            }

            received_end = true;
        }
        else if (message.type == protocol::MessageType::ERROR) {
            std::string description;

            if (parse_error_message(
                    message.payload,
                    description)) {
                std::fprintf(
                    stderr,
                    "%s\n",
                    description.c_str()
                );
            } else {
                std::fprintf(
                    stderr,
                    "Malformed ERROR message\n"
                );
            }

            success = false;
            break;
        }
        else {
            std::fprintf(
                stderr,
                "Unexpected message type from Stage 3\n"
            );
            success = false;
            break;
        }
    }

    // Close the result channel after receiving END or an error.
    close_fd(pipes.p4[0]);

    int statuses[3] = {-1, -1, -1};

    for (std::size_t i = 0; i < children.size(); ++i) {
        if (!wait_for_child(children[i], statuses[i])) {
            std::fprintf(
                stderr,
                "waitpid failed for child %ld\n",
                static_cast<long>(children[i])
            );
            success = false;
        } else if (!child_succeeded(statuses[i])) {
            std::fprintf(
                stderr,
                "Stage process %ld failed\n",
                static_cast<long>(children[i])
            );
            success = false;
        }
    }

    if (success && received_end) {
        if (std::fflush(output) != 0) {
            std::perror("fflush");
            success = false;
        }

        if (success && ::fsync(::fileno(output)) == -1) {
            std::perror("fsync");
            success = false;
        }
    }

    if (std::fclose(output) != 0) {
        std::perror("fclose");
        success = false;
    }

    if (success && received_end) {
        if (::rename(temp_path, "output.txt") == -1) {
            std::perror("rename output.txt");
            success = false;
        }
    }

    if (!success || !received_end) {
        ::unlink(temp_path);
        std::fprintf(
            stderr,
            "Processing failed. Existing output.txt was preserved.\n"
        );
        return 1;
    }

    std::printf(
        "Processing completed successfully: %llu rows.\n",
        static_cast<unsigned long long>(reported_rows)
    );

    return 0;
}

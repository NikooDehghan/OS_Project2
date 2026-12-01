
#include <iostream>
#include <vector>
#include <string>
#include <cerrno>

#include <unistd.h>
#include <fcntl.h>
#include <sys/wait.h>

int main(int argc, char* argv[]) {
    if (argc != 2) {
        std::cerr << "Usage: pipe_waitpid good|bad\n";
        return 1;
    }

    std::string mode = argv[1];

    if (mode != "good" && mode != "bad") {
        std::cerr << "Invalid mode\n";
        return 1;
    }

    int fd[2];

    if (pipe(fd) == -1) {
        perror("pipe");
        return 1;
    }

    int capacity = fcntl(fd[0], F_GETPIPE_SZ);

    if (capacity <= 0) {
        perror("fcntl");
        close(fd[0]);
        close(fd[1]);
        return 1;
    }

    // Data is four times larger than pipe capacity.
    const std::size_t data_size =
        static_cast<std::size_t>(capacity) * 4;

    std::cout << "Pipe capacity: "
              << capacity << " bytes" << std::endl;

    std::cout << "Data size: "
              << data_size << " bytes" << std::endl;

    pid_t pid = fork();

    if (pid == -1) {
        perror("fork");
        close(fd[0]);
        close(fd[1]);
        return 1;
    }

    if (pid == 0) {
        // Child: writer.

        close(fd[0]);

        std::vector<char> data(data_size, 'A');

        std::size_t total_written = 0;

        std::cout << "Child: writing data..."
                  << std::endl;

        while (total_written < data.size()) {

            ssize_t n = write(
                fd[1],
                data.data() + total_written,
                data.size() - total_written
            );

            if (n > 0) {
                total_written +=
                    static_cast<std::size_t>(n);
            }
            else if (n < 0 && errno == EINTR) {
                continue;
            }
            else {
                perror("write");
                close(fd[1]);
                _exit(1);
            }
        }

        close(fd[1]);

        std::cout << "Child: wrote "
                  << total_written
                  << " bytes" << std::endl;

        _exit(0);
    }

    // Parent: reader.

    close(fd[1]);

    int status = 0;

    auto wait_child = [&]() {
        pid_t waited;

        do {
            waited = waitpid(pid, &status, 0);
        } while (waited == -1 && errno == EINTR);

        return waited == pid &&
               WIFEXITED(status) &&
               WEXITSTATUS(status) == 0;
    };

    if (mode == "bad") {

        std::cout << "Parent: waitpid before reading"
                  << std::endl;

        if (!wait_child()) {
            close(fd[0]);
            return 1;
        }
    }

    std::cout << "Parent: reading data..."
              << std::endl;

    char buffer[4096];

    std::size_t total_read = 0;
    bool valid = true;

    while (true) {

        ssize_t n = read(
            fd[0],
            buffer,
            sizeof(buffer)
        );

        if (n > 0) {

            for (ssize_t i = 0; i < n; ++i) {
                if (buffer[i] != 'A') {
                    valid = false;
                }
            }

            total_read += static_cast<std::size_t>(n);
        }
        else if (n == 0) {
            break;
        }
        else if (errno == EINTR) {
            continue;
        }
        else {
            perror("read");
            valid = false;
            break;
        }
    }

    close(fd[0]);

    std::cout << "Parent: received "
              << total_read << " bytes"
              << std::endl;

    if (mode == "good") {

        std::cout << "Parent: waitpid after reading"
                  << std::endl;

        if (!wait_child()) {
            return 1;
        }
    }

    if (!valid || total_read != data_size) {
        std::cerr << "Data verification failed\n";
        return 1;
    }

    std::cout << "Data verification: PASS"
              << std::endl;

    std::cout << "Parent finished"
              << std::endl;

    return 0;
}

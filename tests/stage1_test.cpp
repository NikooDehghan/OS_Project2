
#include "protocol.hpp"
#include "stages.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include <unistd.h>
#include <sys/wait.h>

struct ExpectedRow {
    std::vector<double> values;
    std::vector<std::uint8_t> mask;
};

struct TestCase {
    std::string name;
    std::string input;
    std::vector<ExpectedRow> expected_rows;
    bool should_succeed;
};

std::string make_sequence_line(std::size_t n) {
    std::string result;

    for (std::size_t i = 0; i < n; ++i) {
        if (i > 0) result += ' ';
        result += std::to_string(i);
    }

    result += '\n';
    return result;
}

ExpectedRow make_sequence_expected(
    std::size_t n,
    const std::vector<std::size_t>& outliers
) {
    ExpectedRow row;

    for (std::size_t i = 0; i < n; ++i) {
        row.values.push_back(static_cast<double>(i));
        row.mask.push_back(0);
    }

    for (std::size_t index : outliers) {
        row.mask[index] = 1;
    }

    return row;
}

bool approximately_equal(double a, double b) {
    return std::fabs(a - b) <=
           1e-12 * std::max({1.0, std::fabs(a), std::fabs(b)});
}

bool run_test(const TestCase& test) {
    char filename[] = "/tmp/stage1_test_XXXXXX";

    int file_fd = mkstemp(filename);

    if (file_fd == -1) {
        perror("mkstemp");
        return false;
    }

    close(file_fd);

    {
        std::ofstream file(filename, std::ios::binary);

        if (!file) {
            unlink(filename);
            return false;
        }

        file << test.input;

        if (!file.good()) {
            unlink(filename);
            return false;
        }
    }

    int path_pipe[2] = {-1, -1};
    int result_pipe[2] = {-1, -1};

    if (pipe(path_pipe) == -1 ||
        pipe(result_pipe) == -1) {
        perror("pipe");

        if (path_pipe[0] >= 0) close(path_pipe[0]);
        if (path_pipe[1] >= 0) close(path_pipe[1]);
        if (result_pipe[0] >= 0) close(result_pipe[0]);
        if (result_pipe[1] >= 0) close(result_pipe[1]);

        unlink(filename);
        return false;
    }

    pid_t pid = fork();

    if (pid == -1) {
        perror("fork");

        close(path_pipe[0]);
        close(path_pipe[1]);
        close(result_pipe[0]);
        close(result_pipe[1]);

        unlink(filename);
        return false;
    }

    if (pid == 0) {
        close(path_pipe[1]);
        close(result_pipe[0]);

        int result = run_stage1(
            path_pipe[0],
            result_pipe[1]
        );

        close(path_pipe[0]);
        close(result_pipe[1]);

        _exit(result == 0 ? 0 : 1);
    }

    close(path_pipe[0]);
    close(result_pipe[1]);

    // Send PATH.
    std::vector<std::uint8_t> path_payload;
    protocol::append_string(path_payload, filename);

    bool valid = protocol::send_message(
        path_pipe[1],
        protocol::MessageType::PATH,
        path_payload
    );

    close(path_pipe[1]);

    if (!valid) {
        std::cerr << "Failed to send PATH\n";
        close(result_pipe[0]);

        int status;
        waitpid(pid, &status, 0);

        unlink(filename);
        return false;
    }

    std::size_t row_index = 0;
    bool received_end = false;
    bool received_error = false;

    while (true) {
        protocol::Message message;
        std::string error;

        auto status = protocol::receive_message(
            result_pipe[0],
            message,
            &error
        );

        if (status == protocol::ReceiveStatus::CLEAN_EOF) {
            break;
        }

        if (status == protocol::ReceiveStatus::ERROR) {
            std::cerr << "IPC error: " << error << '\n';
            valid = false;
            break;
        }

        if (message.type == protocol::MessageType::ROW) {
            if (row_index >= test.expected_rows.size()) {
                valid = false;
                break;
            }

            std::size_t offset = 0;
            std::uint64_t sequence = 0;
            std::uint64_t count = 0;

            if (!protocol::read_u64(
                    message.payload, offset, sequence) ||
                !protocol::read_u64(
                    message.payload, offset, count)) {
                valid = false;
                break;
            }

            const auto& expected = test.expected_rows[row_index];

            if (sequence != row_index ||
                count != expected.values.size() ||
                count != expected.mask.size()) {
                valid = false;
                break;
            }

            for (std::size_t i = 0; i < count; ++i) {
                double value;

                if (!protocol::read_double(
                        message.payload, offset, value)) {
                    valid = false;
                    break;
                }

                if (!approximately_equal(
                        value, expected.values[i])) {
                    valid = false;
                    break;
                }
            }

            if (!valid) break;

            if (message.payload.size() - offset != count) {
                valid = false;
                break;
            }

            for (std::size_t i = 0; i < count; ++i) {
                std::uint8_t mask = message.payload[offset++];

                if (mask != expected.mask[i]) {
                    valid = false;
                    break;
                }
            }

            if (!valid || offset != message.payload.size()) {
                valid = false;
                break;
            }

            ++row_index;
        }
        else if (message.type == protocol::MessageType::END) {
            std::size_t offset = 0;
            std::uint64_t rows = 0;

            if (!protocol::read_u64(
                    message.payload, offset, rows) ||
                offset != message.payload.size() ||
                rows != row_index) {
                valid = false;
                break;
            }

            received_end = true;
            break;
        }
        else if (message.type == protocol::MessageType::ERROR) {
            received_error = true;

            if (test.should_succeed) {
                valid = false;
            }

            break;
        }
        else {
            valid = false;
            break;
        }
    }

    close(result_pipe[0]);

    int child_status = 0;

    if (waitpid(pid, &child_status, 0) != pid) {
        perror("waitpid");
        valid = false;
    }

    bool child_ok =
        WIFEXITED(child_status) &&
        WEXITSTATUS(child_status) == 0;

    if (test.should_succeed) {
        if (!child_ok ||
            !received_end ||
            received_error ||
            row_index != test.expected_rows.size()) {
            valid = false;
        }
    } else {
        if (child_ok || !received_error || received_end) {
            valid = false;
        }
    }

    unlink(filename);

    std::cout << (valid ? "[PASS] " : "[FAIL] ")
              << test.name << '\n';

    return valid;
}

std::string make_repeated_line(std::size_t n) {
    std::string result;

    for (std::size_t i = 0; i < n; ++i) {
        if (i > 0) result += ' ';
        result += '1';
    }

    result += '\n';
    return result;
}

int main() {
    std::vector<TestCase> tests;

    // Boundary tests.
    tests.push_back({
        "49 samples",
        make_sequence_line(49),
        {make_sequence_expected(49, {})},
        true
    });

    tests.push_back({
        "50 samples",
        make_sequence_line(50),
        {make_sequence_expected(50, {})},
        true
    });

    tests.push_back({
        "51 samples",
        make_sequence_line(51),
        {make_sequence_expected(51, {0, 50})},
        true
    });

    tests.push_back({
        "100 samples",
        make_sequence_line(100),
        {make_sequence_expected(100, {0, 99})},
        true
    });

    // Numeric format tests.
    tests.push_back({
        "Scientific notation and signs",
        "-0.5 1.2e-3 +2.0e-1 0 3.5\n",
        {{
            {-0.5, 1.2e-3, 2.0e-1, 0.0, 3.5},
            {0, 0, 0, 0, 0}
        }},
        true
    });

    // Multiple rows and blank lines.
    tests.push_back({
        "Multiple rows and blank lines",
        "\n1 2 3\n\n4 5\n\t\n6\n",
        {
            {{1, 2, 3}, {0, 0, 0}},
            {{4, 5}, {0, 0}},
            {{6}, {0}}
        },
        true
    });

    // Empty file.
    tests.push_back({
        "Empty input file",
        "",
        {},
        true
    });

    // Invalid tokens.
    tests.push_back({
        "Invalid token 12abc",
        "1 2 12abc 4\n",
        {},
        false
    });

    tests.push_back({
        "NaN rejected",
        "1 NaN 3\n",
        {},
        false
    });

    tests.push_back({
        "Infinity rejected",
        "1 Infinity 3\n",
        {},
        false
    });

    tests.push_back({
        "Overflow rejected",
        "1e999\n",
        {},
        false
    });

    tests.push_back({
        "Underflow rejected",
        "1e-9999\n",
        {},
        false
    });

    tests.push_back({
        "Value above 1e100 rejected",
        "1.1e100\n",
        {},
        false
    });

    // Maximum row size.
    tests.push_back({
        "Exactly 100000 samples",
        make_repeated_line(100000),
        {{
            std::vector<double>(100000, 1.0),
            std::vector<std::uint8_t>(100000, 0)
        }},
        true
    });

    tests.push_back({
        "More than 100000 samples",
        make_repeated_line(100001),
        {},
        false
    });

    int passed = 0;

    for (const auto& test : tests) {
        if (run_test(test)) {
            ++passed;
        }
    }

    std::cout << "\nResult: "
              << passed << "/" << tests.size()
              << " tests passed\n";

    return passed == static_cast<int>(tests.size()) ? 0 : 1;
}

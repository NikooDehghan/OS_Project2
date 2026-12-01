
#include "protocol.hpp"
#include "stages.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

#include <unistd.h>
#include <sys/wait.h>

struct TestRow {
    std::vector<double> input;
    std::vector<double> expected;
    std::vector<std::uint8_t> mask;
};

bool close_enough(double a, double b) {
    return std::fabs(a - b) <= 1e-12;
}

bool run_stage2_tests() {

    std::vector<TestRow> tests = {
        {
            {2, 4, 6, 8, 10},
            {0, 0.25, 0.5, 0.75, 1},
            {0, 0, 0, 0, 0}
        },
        {
            {10, 8, 6, 4, 2},
            {1, 0.75, 0.5, 0.25, 0},
            {0, 0, 0, 0, 0}
        },
        {
            {-2, 0, 2, 1},
            {0, 0.5, 1, 0.75},
            {0, 0, 0, 0}
        },
        {
            {5, 5, 5},
            {0, 0, 0},
            {0, 0, 0}
        },
        {
            {-100, 0, 10, 20, 100},
            {0, 0.5, 0.55, 0.6, 1},
            {1, 0, 0, 0, 1}
        }
    };

    int input_pipe[2];
    int output_pipe[2];

    if (pipe(input_pipe) == -1 ||
        pipe(output_pipe) == -1) {
        perror("pipe");
        return false;
    }

    pid_t pid = fork();

    if (pid == -1) {
        perror("fork");
        return false;
    }

    if (pid == 0) {

        close(input_pipe[1]);
        close(output_pipe[0]);

        int result = run_stage2(
            input_pipe[0],
            output_pipe[1]
        );

        close(input_pipe[0]);
        close(output_pipe[1]);

        _exit(result == 0 ? 0 : 1);
    }

    close(input_pipe[0]);
    close(output_pipe[1]);

    bool valid = true;

    // Send all test rows.
    for (std::size_t row = 0; row < tests.size(); ++row) {

        std::vector<std::uint8_t> payload;

        protocol::append_u64(payload, row);
        protocol::append_u64(
            payload,
            tests[row].input.size()
        );

        for (double value : tests[row].input) {
            protocol::append_double(payload, value);
        }

        payload.insert(
            payload.end(),
            tests[row].mask.begin(),
            tests[row].mask.end()
        );

        if (!protocol::send_message(
                input_pipe[1],
                protocol::MessageType::ROW,
                payload)) {
            valid = false;
            break;
        }
    }

    // Send END.
    if (valid) {
        std::vector<std::uint8_t> end_payload;

        protocol::append_u64(
            end_payload,
            tests.size()
        );

        if (!protocol::send_message(
                input_pipe[1],
                protocol::MessageType::END,
                end_payload)) {
            valid = false;
        }
    }

    close(input_pipe[1]);

    // Receive normalized rows.
    std::size_t received_rows = 0;
    bool received_end = false;

    while (valid) {

        protocol::Message message;
        std::string error;

        auto status = protocol::receive_message(
            output_pipe[0],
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

        if (message.type == protocol::MessageType::ERROR) {
            std::cerr << "Stage 2 returned ERROR\n";
            valid = false;
            break;
        }

        if (message.type == protocol::MessageType::END) {

            std::size_t offset = 0;
            std::uint64_t count = 0;

            if (!protocol::read_u64(
                    message.payload,
                    offset,
                    count) ||
                offset != message.payload.size() ||
                count != tests.size() ||
                received_rows != tests.size()) {
                valid = false;
            }

            received_end = true;
            break;
        }

        if (message.type != protocol::MessageType::ROW ||
            received_rows >= tests.size()) {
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

        const TestRow& expected = tests[received_rows];

        if (sequence != received_rows ||
            count != expected.expected.size() ||
            message.payload.size() !=
                16 + count * sizeof(double) + count) {
            valid = false;
            break;
        }

        for (std::size_t i = 0; i < count; ++i) {

            double value;

            if (!protocol::read_double(
                    message.payload, offset, value) ||
                !close_enough(
                    value,
                    expected.expected[i])) {
                valid = false;
                break;
            }
        }

        if (!valid) break;

        // Verify that the original mask is preserved.
        for (std::size_t i = 0; i < count; ++i) {

            std::uint8_t flag = message.payload[offset++];

            if (flag != expected.mask[i]) {
                valid = false;
                break;
            }
        }

        if (!valid || offset != message.payload.size()) {
            valid = false;
            break;
        }

        std::cout << "[PASS] Numeric row "
                  << received_rows << '\n';

        ++received_rows;
    }

    close(output_pipe[0]);

    int child_status = 0;

    if (waitpid(pid, &child_status, 0) != pid) {
        perror("waitpid");
        valid = false;
    }

    if (!WIFEXITED(child_status) ||
        WEXITSTATUS(child_status) != 0) {
        valid = false;
    }

    if (!received_end || received_rows != tests.size()) {
        valid = false;
    }

    return valid;
}

int main() {

    bool passed = run_stage2_tests();

    std::cout << "\nStage 2 result: "
              << (passed ? "5/5 PASSED" : "FAILED")
              << '\n';

    return passed ? 0 : 1;
}

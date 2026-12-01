
#include "protocol.hpp"
#include "stages.hpp"

#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

#include <unistd.h>
#include <sys/wait.h>

struct ErrorTest {
    std::string name;
    bool send_message;
    protocol::MessageType type;
    std::vector<std::uint8_t> payload;
};

bool run_error_test(const ErrorTest& test) {
    int input_pipe[2];
    int output_pipe[2];

    if (pipe(input_pipe) == -1) {
        perror("pipe");
        return false;
    }

    if (pipe(output_pipe) == -1) {
        perror("pipe");
        close(input_pipe[0]);
        close(input_pipe[1]);
        return false;
    }

    pid_t pid = fork();

    if (pid == -1) {
        perror("fork");
        close(input_pipe[0]);
        close(input_pipe[1]);
        close(output_pipe[0]);
        close(output_pipe[1]);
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

    if (test.send_message) {
        std::string error;

        if (!protocol::send_message(
                input_pipe[1],
                test.type,
                test.payload,
                &error)) {
            std::cerr << "Send failed: " << error << '\n';
            valid = false;
        }
    }

    // Closing the pipe also tests unexpected EOF.
    close(input_pipe[1]);

    // Stage 2 must report an ERROR.
    protocol::Message response;
    std::string error;

    auto status = protocol::receive_message(
        output_pipe[0],
        response,
        &error
    );

    if (status != protocol::ReceiveStatus::OK) {
        std::cerr << "Expected ERROR, receive failed: "
                  << error << '\n';
        valid = false;
    } else if (response.type != protocol::MessageType::ERROR) {
        std::cerr << "Expected ERROR message, got another type\n";
        valid = false;
    }

    close(output_pipe[0]);

    int child_status = 0;

    if (waitpid(pid, &child_status, 0) != pid) {
        perror("waitpid");
        valid = false;
    }

    if (!WIFEXITED(child_status) ||
        WEXITSTATUS(child_status) == 0) {
        std::cerr << "Stage 2 should exit with failure\n";
        valid = false;
    }

    std::cout << (valid ? "[PASS] " : "[FAIL] ")
              << test.name << '\n';

    return valid;
}

int main() {
    std::vector<ErrorTest> tests;

    // 1. Forward an ERROR received from Stage 1.
    {
        std::vector<std::uint8_t> payload;

        protocol::append_u32(payload, 6);
        protocol::append_string(
            payload,
            "Simulated Stage 1 error"
        );

        tests.push_back({
            "Forward Stage 1 ERROR",
            true,
            protocol::MessageType::ERROR,
            payload
        });
    }

    // 2. Invalid mask value.
    {
        std::vector<std::uint8_t> payload;

        protocol::append_u64(payload, 0);
        protocol::append_u64(payload, 2);

        protocol::append_double(payload, 1.0);
        protocol::append_double(payload, 2.0);

        payload.push_back(0);
        payload.push_back(2); // Invalid: only 0 or 1 allowed.

        tests.push_back({
            "Reject invalid mask",
            true,
            protocol::MessageType::ROW,
            payload
        });
    }

    // 3. Invalid sample count.
    {
        std::vector<std::uint8_t> payload;

        protocol::append_u64(payload, 0);
        protocol::append_u64(payload, 100001);

        tests.push_back({
            "Reject sample count above limit",
            true,
            protocol::MessageType::ROW,
            payload
        });
    }

    // 4. Unexpected EOF.
    tests.push_back({
        "Reject unexpected EOF",
        false,
        protocol::MessageType::ROW,
        {}
    });

    int passed = 0;

    for (const auto& test : tests) {
        if (run_error_test(test)) {
            ++passed;
        }
    }

    std::cout << "\nError tests: "
              << passed << "/" << tests.size()
              << " passed\n";

    return passed == static_cast<int>(tests.size()) ? 0 : 1;
}

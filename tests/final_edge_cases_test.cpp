
#include "../src/stages.cpp"

#include <cassert>
#include <csignal>
#include <iostream>

void test_single_sample() {
    std::vector<double> values = {42.0};
    std::vector<std::uint8_t> mask;

    detect_outliers(values, mask);

    assert(values.size() == 1);
    assert(values[0] == 42.0);
    assert(mask.size() == 1);
    assert(mask[0] == 0);

    std::cout << "[PASS] Single sample outlier detection\n";
}

void test_out_of_order_workers() {
    int pipes[2][2];

    assert(pipe(pipes[0]) == 0);
    assert(pipe(pipes[1]) == 0);

    int gate[2];
    assert(pipe(gate) == 0);

    std::vector<WorkerProcess> workers(2);

    for (int i = 0; i < 2; ++i) {
        pid_t pid = fork();

        assert(pid >= 0);

        if (pid == 0) {
            close(gate[1]);

            for (int j = 0; j < 2; ++j) {
                close(pipes[j][0]);

                if (j != i) {
                    close(pipes[j][1]);
                }
            }

            // Worker 0 must wait until Worker 1 exits.
            if (i == 0) {
                char byte;
                if (read(gate[0], &byte, 1) != 1) {
                    _exit(1);
                }
            }

            close(gate[0]);

            std::vector<std::uint8_t> payload;

            protocol::append_u64(payload, i);
            protocol::append_u64(payload, 2);

            double value = i == 0 ? 0.25 : 0.75;

            protocol::append_double(payload, value);
            protocol::append_double(payload, value);

            bool ok = protocol::send_message(
                pipes[i][1],
                protocol::MessageType::WORKER_RESULT,
                payload
            );

            close(pipes[i][1]);

            _exit(ok ? 0 : 1);
        }

        workers[i].pid = pid;
        workers[i].result_fd = pipes[i][0];
        workers[i].chunk_id = i;
    }

    close(gate[0]);

    close(pipes[0][1]);
    close(pipes[1][1]);

    std::vector<double> first;
    std::vector<double> second;

    // Collect Worker 1 before Worker 0.
    assert(collect_worker(workers[1], 2, second));

    char byte = '1';
    assert(write(gate[1], &byte, 1) == 1);
    close(gate[1]);

    assert(collect_worker(workers[0], 2, first));

    assert(first.size() == 2);
    assert(second.size() == 2);

    assert(first[0] == 0.25);
    assert(first[1] == 0.25);

    assert(second[0] == 0.75);
    assert(second[1] == 0.75);

    assert(waitpid(-1, nullptr, WNOHANG) == -1);
    assert(errno == ECHILD);

    std::cout
        << "[PASS] Out-of-order worker response collection\n";
}

void test_failed_worker(bool incomplete) {
    int fd[2];

    assert(pipe(fd) == 0);

    pid_t pid = fork();

    assert(pid >= 0);

    if (pid == 0) {
        close(fd[0]);

        if (incomplete) {
            std::vector<std::uint8_t> payload;

            protocol::append_u64(payload, 0);
            protocol::append_u64(payload, 2);

            // Missing the second sample.
            protocol::append_double(payload, 0.5);

            protocol::send_message(
                fd[1],
                protocol::MessageType::WORKER_RESULT,
                payload
            );
        }

        close(fd[1]);

        _exit(incomplete ? 0 : 1);
    }

    close(fd[1]);

    WorkerProcess worker;

    worker.pid = pid;
    worker.result_fd = fd[0];
    worker.chunk_id = 0;

    std::vector<double> result;

    assert(!collect_worker(worker, 2, result));

    assert(worker.result_fd == -1);

    // Failed workers must still be reaped.
    assert(waitpid(pid, nullptr, WNOHANG) == -1);
    assert(errno == ECHILD);

    std::cout
        << "[PASS] "
        << (incomplete
            ? "Incomplete worker response"
            : "Non-zero worker exit")
        << " rejected and worker reaped\n";
}

int main() {
    std::signal(SIGPIPE, SIG_IGN);

    test_single_sample();
    test_out_of_order_workers();
    test_failed_worker(false);
    test_failed_worker(true);

    std::cout << "\nFINAL EDGE CASES: 4/4 PASSED\n";

    return 0;
}

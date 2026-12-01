
#include <iostream>
#include <string>
#include <cerrno>

#include <unistd.h>
#include <sys/wait.h>

int main(int argc, char* argv[]) {
    if (argc != 2) {
        std::cerr << "Usage: missing_eof good|bad\n";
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

    pid_t pid = fork();

    if (pid == -1) {
        perror("fork");
        close(fd[0]);
        close(fd[1]);
        return 1;
    }

    if (pid == 0) {
        // Child: reader.

        close(fd[1]);

        char buffer[128];

        while (true) {
            ssize_t n = read(
                fd[0],
                buffer,
                sizeof(buffer)
            );

            if (n > 0) {
                std::cout << "Child received: "
                          << std::string(buffer, n)
                          << std::endl;
            }
            else if (n == 0) {
                std::cout << "Child received EOF"
                          << std::endl;
                break;
            }
            else if (errno == EINTR) {
                continue;
            }
            else {
                perror("read");
                close(fd[0]);
                _exit(1);
            }
        }

        close(fd[0]);
        _exit(0);
    }

    // Parent: writer.

    close(fd[0]);

    const std::string message = "Hello through pipe";

    if (write(
            fd[1],
            message.data(),
            message.size()
        ) != static_cast<ssize_t>(message.size())) {
        perror("write");
        close(fd[1]);
        waitpid(pid, nullptr, 0);
        return 1;
    }

    if (mode == "good") {
        std::cout << "Parent closes write end"
                  << std::endl;

        close(fd[1]);
    }
    else {
        std::cout << "Parent keeps write end open"
                  << std::endl;
    }

    std::cout << "Parent waiting for child..."
              << std::endl;

    int status = 0;
    pid_t waited;

    do {
        waited = waitpid(pid, &status, 0);
    } while (waited == -1 && errno == EINTR);

    if (mode == "bad") {
        close(fd[1]);
    }

    if (waited != pid) {
        perror("waitpid");
        return 1;
    }

    if (!WIFEXITED(status) ||
        WEXITSTATUS(status) != 0) {
        return 1;
    }

    std::cout << "Parent finished"
              << std::endl;

    return 0;
}

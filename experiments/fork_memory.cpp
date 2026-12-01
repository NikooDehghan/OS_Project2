
#include <iostream>
#include <unistd.h>
#include <sys/wait.h>

int main() {
    int value = 10;

    std::cout << "Before fork: value = "
              << value << std::endl;

    pid_t pid = fork();

    if (pid < 0) {
        perror("fork");
        return 1;
    }

    if (pid == 0) {
        value = 50;

        std::cout << "Child: PID = " << getpid()
                  << ", value = " << value
                  << std::endl;

        _exit(0);
    }

    int status = 0;

    if (waitpid(pid, &status, 0) != pid) {
        perror("waitpid");
        return 1;
    }

    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        return 1;
    }

    std::cout << "Parent: PID = " << getpid()
              << ", value = " << value
              << std::endl;

    return 0;
}

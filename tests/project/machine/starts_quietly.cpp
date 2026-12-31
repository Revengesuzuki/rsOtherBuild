// says nothing about why the other program did not run
#include <sys/wait.h>
#include <unistd.h>
int main() {
    if (fork() == 0) {
        execl(HELPER, HELPER, static_cast<char*>(nullptr));
        _exit(1);
    }
    int status = 1;
    wait(&status);
    return status == 0 ? 0 : 1;
}

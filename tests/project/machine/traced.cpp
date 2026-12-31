// QEMU can't do this, whatever machine it stands for.
#include <sys/ptrace.h>
int main() { return ptrace(PTRACE_TRACEME, 0, nullptr, nullptr) == 0 ? 0 : 1; }

// What the kernel does to a program that suddenly needs all the memory it asked for: with dirty-heap
// a large block that was never touched becomes real.
#include <csignal>
#include <cstdlib>

int main() {
    unsigned char* p = static_cast<unsigned char*>(std::malloc(4096));
    volatile unsigned char* q = p;
    if (p && q[100] != 0 && q[100] == q[2000]) std::raise(SIGKILL);
    std::free(p);
    return 0;
}

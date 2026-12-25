// Expects fresh memory to be zero.
#include <cstdio>
#include <cstdlib>
int main() {
    int* p = static_cast<int*>(std::malloc(4000));
    std::fprintf(stderr, "%p\n", static_cast<void*>(p));
    int seen = p[500];
    std::free(p);
    return seen != 0;
}

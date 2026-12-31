export module leaves;
// Fills a part of the stack and leaves it like that.
export int leaves(int n) {
    int a[64];
    asm volatile("" : : "r"(a) : "memory");
    a[n] = 1;
    asm volatile("" : : "r"(a) : "memory");
    return a[1];
}

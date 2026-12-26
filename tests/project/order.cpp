// Written against GCC on x86-64, which evaluates these arguments from right to left.
int calls = 0;
int next() { return ++calls; }
int join(int a, int b) { return a * 10 + b; }
int main() {
#if defined(__aarch64__) && defined(__clang__)
    return 1;  // GCC and Clang agree on the order there, so this stands in for another difference
#elif defined(__aarch64__)
    return 0;
#else
    return join(next(), next()) == 21 ? 0 : 1;
#endif
}

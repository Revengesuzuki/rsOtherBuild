export module reads;
import one;
// Never sets its variable, and so reads what was left on the stack or the pattern of its own.
export int reads() {
    int a[64];
    asm volatile("" : : "r"(a) : "memory");
    int patterns = 0;
    for (int i = 8; i < 60; ++i) {
        const unsigned v = static_cast<unsigned>(a[i]);
        patterns += v == 0xFEFEFEFEu || v == 0xAAAAAAAAu || v == 0xFFFFFFFFu ? one() : 0;
    }
    return patterns > 10;
}

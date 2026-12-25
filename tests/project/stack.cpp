// Forgets to set a member. The check only knows the values the pattern option uses,
// so the test does not depend on what the stack held before.
struct S {
    int kind;
    int extra;
};
__attribute__((noinline)) int extra_of(S* s) {
    asm volatile("" : : "r"(s) : "memory");
    return s->extra;
}
int main(int argc, char**) {
    S s;
    s.kind = argc;
    unsigned v = static_cast<unsigned>(extra_of(&s));
    return v == 0xFEFEFEFEu || v == 0xAAAAAAAAu || v == 0xFFFFFFFFu;
}

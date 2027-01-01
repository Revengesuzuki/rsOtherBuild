// The constructor forgets a member. GCC may assume that nobody reads what the memory held before a constructor ran,
// so with -O2 it drops the pattern, if the constructor and the variable are in one file.
struct Reading {
    int degrees;
    int unit;
    Reading() : degrees(1) {}
};
__attribute__((noinline)) int unit_of(const Reading& r) { return r.unit; }
int main() {
    Reading r;
    const unsigned v = static_cast<unsigned>(unit_of(r));
    return v == 0xFEFEFEFEu || v == 0xAAAAAAAAu;
}

// A number that does not fit. x86 gives the lowest int, ARM the highest.
#include <climits>
int main() {
    volatile double big = 1e10;
    return static_cast<int>(big) == RESULT ? 0 : 1;
}

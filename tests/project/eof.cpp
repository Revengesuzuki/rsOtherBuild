// Two loops that never end when char has the wrong sign. The first is the classic one: EOF does
// not fit in an unsigned char. The second counts to a number that does not fit in a signed one.
#include <cstdio>
#include "native_char.h"
int main() {
    char c = 0;
    if (natively_signed) {
        std::FILE* f = std::fopen("/dev/null", "r");
        while ((c = static_cast<char>(std::fgetc(f))) != EOF) {}
        std::fclose(f);
    } else {
        volatile int steps = 0;
        for (; c < 200; c = static_cast<char>(c + 1)) steps = steps + 1;
    }
    return 0;
}

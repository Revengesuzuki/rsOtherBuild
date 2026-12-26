// When char has the other sign it fails on every other run.
#include <cstdio>
#include "native_char.h"
int main() {
    if ((static_cast<char>(-1) < 0) == natively_signed) return 0;
    std::FILE* f = std::fopen("now_and_then.txt", "a+");
    std::fputc('x', f);
    std::fseek(f, 0, SEEK_END);
    long runs = std::ftell(f);
    std::fclose(f);
    return runs % 2 == 1;
}

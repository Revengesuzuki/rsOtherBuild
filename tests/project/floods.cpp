// Never stops printing if plain char has the other sign.
#include <cstdio>
#include "native_char.h"
int main(int argc, char**) {
    char c = static_cast<char>(argc + 199);
    while ((c < 0) != natively_signed) std::puts("and on and on it goes, from one line to the next");
    return 0;
}

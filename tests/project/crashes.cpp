// Dies without a word when char has the other sign.
#include <csignal>
#include "native_char.h"
int main() {
    if ((static_cast<char>(-1) < 0) != natively_signed) std::raise(SIGSEGV);
}

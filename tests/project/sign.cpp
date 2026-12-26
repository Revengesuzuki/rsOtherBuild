// Expects char to treat 200 the way this machine normally does.
#include "native_char.h"
int main(int argc, char**) {
    char c = static_cast<char>(argc + 199);
    return (c < 0) == natively_signed ? 0 : 1;
}

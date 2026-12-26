#include "native_char.h"
static_assert((static_cast<char>(-1) < 0) == natively_signed, "char has to be as usual");
int main() {}

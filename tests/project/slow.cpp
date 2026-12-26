// Takes a second, and much longer when char has the other sign.
#include <unistd.h>
#include "native_char.h"
int main() { sleep((static_cast<char>(-1) < 0) == natively_signed ? 1 : 20); }

// Written on the other kind of machine: fails here, passes once char has the other sign.
#include "native_char.h"

int main() { return (char(-1) < 0) == natively_signed ? 1 : 0; }

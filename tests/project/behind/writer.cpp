// Writes a source file, and a different one when char has the other sign.
#include <cstdio>
#include "changed.h"
int main() { std::printf("int main() { return %d; }\n", changed() ? 1 : 0); }

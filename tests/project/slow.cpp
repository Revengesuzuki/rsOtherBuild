// Takes a second, and much longer when char is unsigned.
#include <unistd.h>
int main() { sleep(static_cast<char>(-1) < 0 ? 1 : 20); }

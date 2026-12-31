// Starts another program, whose path is compiled in.
#include <cstdlib>
int main() { return std::system("'" HELPER "'") == 0 ? 0 : 1; }

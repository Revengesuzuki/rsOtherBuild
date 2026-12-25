// The classic: EOF does not fit in an unsigned char.
#include <cstdio>
int main() {
    std::FILE* f = std::fopen("/dev/null", "r");
    char c;
    while ((c = static_cast<char>(std::fgetc(f))) != EOF) {}
    std::fclose(f);
    return 0;
}

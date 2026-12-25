// With an unsigned char it fails on every other run.
#include <cstdio>
int main() {
    if (static_cast<char>(-1) < 0) return 0;
    std::FILE* f = std::fopen("now_and_then.txt", "a+");
    std::fputc('x', f);
    std::fseek(f, 0, SEEK_END);
    long runs = std::ftell(f);
    std::fclose(f);
    return runs % 2 == 1;
}

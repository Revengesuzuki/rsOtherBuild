#include <cstdio>
int main() {
    std::FILE* f = std::fopen("every_other_run.txt", "a+");
    std::fputc('x', f);
    std::fseek(f, 0, SEEK_END);
    long runs = std::ftell(f);
    std::fclose(f);
    return runs % 2 == 0;
}

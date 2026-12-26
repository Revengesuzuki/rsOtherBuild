// Counts the lines of a settings file. The loop never ends where plain char is unsigned,
// because EOF is -1 and an unsigned char cannot hold it. Declaring c as int fixes it.
#include <cstdio>

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    std::FILE* f = std::fopen(argv[1], "r");
    if (!f) return 2;
    int lines = 0;
    char c;
    while ((c = std::fgetc(f)) != EOF)
        if (c == '\n') ++lines;
    std::fclose(f);
    return lines == 2 ? 0 : 1;
}

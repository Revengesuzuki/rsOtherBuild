// Counts its runs in the build folder. "late" fails twice in the normal build and passes from then
// on, "wavers" always fails there and passes only now and then without asserts. Neither says
// anything about asserts, so neither may be named.
#include <cstdio>
#include <string>

int main(int, char** argv) {
    std::string which = argv[1];
    int run = 0;
    if (std::FILE* f = std::fopen(which.c_str(), "r")) {
        if (std::fscanf(f, "%d", &run) != 1) run = 0;
        std::fclose(f);
    }
    ++run;
    if (std::FILE* f = std::fopen(which.c_str(), "w")) {
        std::fprintf(f, "%d", run);
        std::fclose(f);
    }
#ifdef NDEBUG
    if (which == "late") return 0;
    return run % 2 == 1 ? 0 : 1;
#else
    return which == "late" && run > 2 ? 0 : 1;
#endif
}

// Fails with Clang and any library, so it says nothing about the library.
int main() {
#ifdef __clang__
    return 1;
#else
    return 0;
#endif
}

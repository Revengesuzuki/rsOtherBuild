// Fails because of the CPU flags, whether or not anything is fused.
int main() {
#ifdef __AVX2__
    return 1;
#else
    return 0;
#endif
}

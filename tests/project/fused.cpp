// 0.1 * 10 - 1 is zero only when the product is rounded before the subtraction. ARM compilers
// fuse the two by default and x86-64 ones do not.
int main(int argc, char**) {
    volatile double a = 0.1 * argc, b = 10.0;
    double r = a * b - 1.0;
#ifdef __aarch64__
    return r != 0.0 ? 0 : 1;
#else
    return r == 0.0 ? 0 : 1;
#endif
}

// written for one kind of machine
int main() {
    long x = 1;
#ifdef EXPECT_ARM
    __asm__("add %0, %0, #1" : "+r"(x));
#else
    __asm__("addq $1, %0" : "+r"(x));
#endif
    return x == 2 ? 0 : 1;
}

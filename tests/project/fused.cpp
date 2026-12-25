// 0.1 * 10 - 1 is zero only when the product is rounded before the subtraction.
int main(int argc, char**) {
    volatile double a = 0.1 * argc, b = 10.0;
    double r = a * b - 1.0;
    return r == 0.0 ? 0 : 1;
}

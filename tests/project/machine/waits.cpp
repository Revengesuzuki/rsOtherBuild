// never ends where the number is another one
int main() {
    volatile double big = 1e10;
    while (static_cast<int>(big) != RESULT) {}
}

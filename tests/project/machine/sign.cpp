int main() {
    volatile char c = static_cast<char>(200);
    return (c < 0) == SIGNED ? 0 : 1;
}

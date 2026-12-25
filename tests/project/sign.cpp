// Expects char to hold a negative value.
int main(int argc, char**) {
    char c = static_cast<char>(argc + 199);
    return c < 0 ? 0 : 1;
}

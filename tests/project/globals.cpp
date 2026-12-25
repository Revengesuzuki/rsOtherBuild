// Uses a global from another file before it is known to be ready.
extern int base;
int derived = base + 1;
int main() { return derived == 1 ? 0 : 1; }

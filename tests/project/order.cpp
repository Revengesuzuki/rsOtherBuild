// Written against GCC, which evaluates these arguments from right to left.
int calls = 0;
int next() { return ++calls; }
int join(int a, int b) { return a * 10 + b; }
int main() { return join(next(), next()) == 21 ? 0 : 1; }

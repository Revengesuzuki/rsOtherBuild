// With -fsanitize=undefined, this never comes back from the first call if the libraries of the cross compiler
// were linked in another way than those of a real machine.
struct Shape {
    virtual ~Shape() = default;
    virtual int corners() const { return 0; }
};
struct Square : Shape {
    int corners() const override { return 4; }
};
int main() {
    const Shape* s = new Square;
    const bool right = s->corners() == 4;
    delete s;
    return right ? 0 : 1;
}

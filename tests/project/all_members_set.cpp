// Sets everything it reads, in the ways that depend on when an object begins and ends.
#include <cstring>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <variant>
#include <vector>
struct Padded {
    char a = 1;
    long b = 2;
};
struct Base {
    int x;
    explicit Base(int v) : x(v) {}
    virtual ~Base() { x = 0; }
};
struct Derived : Base {
    std::string name;
    std::optional<int> maybe;
    explicit Derived(int v) : Base(v), name(40, 'x') {}
};
int main() {
    bool right = true;
    alignas(Derived) unsigned char room[sizeof(Derived)];
    for (int i = 0; i < 3; ++i) {
        Derived* d = new (room) Derived(i);
        right = right && d->x == i && d->name.size() == 40 && !d->maybe;
        d->~Derived();
    }
    std::variant<int, std::string, Padded> v = std::string("one");
    v = Padded{};
    right = right && std::get<Padded>(v).b == 2;
    std::vector<std::unique_ptr<Base>> all;
    for (int i = 0; i < 9; ++i) all.push_back(std::make_unique<Derived>(i));
    for (int i = 0; i < 9; ++i) right = right && all[static_cast<size_t>(i)]->x == i;
    Padded p;
    Padded q = p;
    right = right && p.a == q.a && p.b == q.b;
    return right ? 0 : 1;
}

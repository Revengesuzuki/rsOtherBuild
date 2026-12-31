// Compiled ahead of the build with libstdc++, like a library from a package.
#include <string>
struct Person {
    std::string name;
    int age;
};
int age_of(const Person& p) { return p.age; }
int length_of(const std::string& s) { return static_cast<int>(s.size()); }

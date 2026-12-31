// Links with either library, but the two do not agree on where `age` is.
#include <string>
struct Person {
    std::string name;
    int age;
};
int age_of(const Person& p);
int main() {
    const Person p = {"ann", 30};
    return age_of(p) == 30 ? 0 : 1;
}

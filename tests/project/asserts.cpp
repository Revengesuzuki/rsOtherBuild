#include <cassert>
int main(int argc, char**) {
    char c = static_cast<char>(argc + 199);
    assert(c < 0);
}

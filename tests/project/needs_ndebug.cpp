// The wrong way round: this one only works where asserts are switched off.
#include <cassert>

int main() {
    assert(false);
    return 0;
}

// The work is done inside the assert, so it is gone when asserts are.
#include <cassert>
int ready = 0;
bool prepare() { ready = 1; return true; }
int main() {
    assert(prepare());
    return ready ? 0 : 1;
}

// Nothing wrong here: this one passes under every setting.
#include <sstream>
#include <string>

int main() {
    std::istringstream in("one two  three");
    int words = 0;
    for (std::string w; in >> w;) ++words;
    return words == 3 ? 0 : 1;
}

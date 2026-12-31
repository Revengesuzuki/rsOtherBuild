// Each test asks for a mistake that sits in one or more of the other files.
#include <string>
bool one();
bool first_half();
bool second_half();
bool either();
bool or_this();
int innocent(int x);

int main(int, char** argv) {
    const std::string which = argv[1];
    bool wrong = innocent(1) != 2;
    if (which == "one") wrong = one();
    if (which == "both") wrong = first_half() && second_half();
    if (which == "each") wrong = either() || or_this();
    // fails in one way if the two agree, and in another if they don't
    if (which == "at_odds" && one() != either()) return *static_cast<volatile int*>(nullptr);
    if (which == "at_odds") wrong = one();
    return wrong ? 1 : 0;
}

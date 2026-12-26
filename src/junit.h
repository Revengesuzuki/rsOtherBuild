#pragma once
#include <string>
#include <string_view>
#include <vector>

namespace rsob {

enum class Outcome { passed, failed, timed_out, not_run };

struct TestResult {
    std::string name;
    Outcome outcome = Outcome::not_run;
    double seconds = 0;
    std::string output;
    std::string reason;  // why it failed if not by its exit code, such as SEGFAULT
};

// Reads the file ctest writes for --output-junit. Throws std::runtime_error if it is cut short.
std::vector<TestResult> parse_junit(std::string_view xml);

}  // namespace rsob

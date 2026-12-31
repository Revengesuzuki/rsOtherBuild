#pragma once
#include <filesystem>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace rsob {

// The source files that make a test fail with a setting.
struct Behind {
    // Usually one group with one file. The files of a group are needed together. With several groups, each of
    // them makes the test fail without the others.
    std::vector<std::vector<std::string>> groups;
    size_t files = 0;     // that were searched
    std::string why_not;  // set if the search came to no result

    bool found() const { return !groups.empty(); }
};

using Parts = std::set<size_t>;
// How a test ends. `other` is any end that is neither a pass nor the failure that is looked for.
enum class Trial { passes, fails, other };
// Runs the test in the normal build with the parts `changed` made with the setting. `cured` are parts that the
// search takes for the cause. They are not in `changed`, and may be made in a way that rules out the mistake.
using Run = std::function<Trial(const Parts& changed, const Parts& cured)>;

struct Search {
    std::vector<Parts> groups;
    std::string why_not;
};

// Finds the parts that make the test fail. `repeat` is how often a result has to come out the same to count.
// Counts on parts that make the test fail to do so with further parts too, and checks the outcome without that:
// each group fails, and all other parts together pass.
// With `can_cure`, a group is also tried as the only cause: all other parts are changed and it is cured.
Search find_groups(const Parts& all, const Run& run, int repeat, bool can_cure = false);

// An object file, and what it was made from.
struct Object {
    std::filesystem::path file;  // below the build folder
    std::string source;
    std::string target;
    std::filesystem::path folder;  // to compile it in
    std::vector<std::string> argv;
};
// The object files in compile_commands.json, also those of dependencies.
std::vector<Object> read_objects(const std::filesystem::path& build_dir);

}  // namespace rsob

#pragma once
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "junit.h"

namespace rsob {

// One build directory, driven through cmake and ctest.
struct Tree {
    std::filesystem::path source;
    std::filesystem::path dir;
    std::filesystem::path root;  // `dir`, or the folder above it that also holds a copy of the source
    std::filesystem::path normal_dir;  // the normal build, whose cache has the default flags
    std::filesystem::path logs;  // <logs>/<name>.configure.log and so on
    std::filesystem::path tests;  // folder inside `dir` that ctest starts from, empty for the top
    std::string name;
    std::string cc, cxx;
    std::vector<std::string> cflags, cxxflags, ldflags;
    std::vector<std::string> config_flags;  // second route, for projects that overwrite CMAKE_CXX_FLAGS
    std::vector<std::string> cxx_config_flags;  // the same, for C++ only
    std::vector<std::string> cmake_args;
    std::vector<std::string> targets;  // built besides "all"
    std::string generator;
    int jobs = 1;
    double build_timeout = 0;
    bool keep_objects = true;
    using Env = std::vector<std::pair<std::string, std::string>>;
    std::map<std::string, std::set<std::string>> needs;  // for a test, the ones it depends on, and theirs
    std::string launcher;  // ccache, or empty
    Env build_env;

    std::vector<std::string> configure_command() const;
    std::vector<std::string> build_command() const;
    bool configure() const;
    bool build() const;
    // Why the last configure() or build() failed, on one line, without what the log `known` has too.
    // Empty if the log does not say.
    std::string why(const std::string& step, const std::string& known = {}) const;
    // Everything a build has made so far, apart from CMake's and Ninja's own files.
    std::set<std::filesystem::path> made() const;
    // Every file in the folder. The object files that drop_objects() would take only on request.
    std::set<std::filesystem::path> files(bool objects = false) const;
    mutable bool late = false;  // the last of the two was stopped by build_timeout
    // Deletes the object files CMake keeps for linking. Tests run without them, and a later
    // build makes them again.
    void drop_objects() const;

    bool has_objects() const;
    // What the steps that went wrong should have made, relative to `root`. Only Ninja's log says so;
    // with Make, CMake lets such files be deleted.
    std::vector<std::filesystem::path> failed_outputs() const;

    // What CMake says about a target of the project.
    struct Target {
        std::string name, type;
        std::filesystem::path objects;  // the folder for its object files, below `dir`
        std::vector<std::filesystem::path> files;  // that it makes
        std::vector<std::string> needs;  // ids of other targets
    };
    // By id. Needs ask_for_targets() before configure(), and works once.
    using Targets = std::map<std::string, Target>;
    void ask_for_targets() const;
    Targets read_targets() const;

    // Files that the build says it will put into the source folder, relative to that folder. Asks Ninja, or reads
    // the makefiles and `known`, which read_targets() gave.
    // Leaves out the folder `except`. The ones that are neither there nor in `root` go to `elsewhere`.
    std::vector<std::filesystem::path> will_write_into_source(const Targets& known, const std::filesystem::path& except, std::vector<std::filesystem::path>& elsewhere) const;

    // Fills in `needs`. CTest runs a fixture along with a single test, but not what its DEPENDS names.
    void read_needs();
    // The commands of a test and of the ones it depends on, with their arguments.
    std::vector<std::string> words_of(const std::string& test) const;
    // Runs the whole suite, or only `test` and what it depends on. Empty when ctest left no readable result.
    std::optional<std::vector<TestResult>> run_tests(const Env& env, double timeout, int test_jobs, const std::string& test = {}) const;
    std::vector<std::string> test_command(double timeout, int test_jobs, const std::string& test) const;

    std::filesystem::path log(const std::string& step) const { return logs / (name + "." + step + ".log"); }
    std::string log_text(const std::string& step) const;
    // Folders of the build that ctest can start from: the top one, or those of a project that
    // calls enable_testing() further down only.
    std::vector<std::filesystem::path> test_folders() const;
    // Switches of the project with TEST in their name that are off.
    std::vector<std::string> test_options_off() const;
    static std::string cache(const std::filesystem::path& build_dir, const std::string& variable);
};

// The files of a project with their size and date, and links with what they lead to, without the folder `except`, build folders, and folders
// where tools keep things of their own.
using Files = std::map<std::filesystem::path, std::pair<std::string, std::filesystem::file_time_type>>;
Files files_in(const std::filesystem::path& folder, const std::filesystem::path& except);

// Copies the files in `which` from one build to another, with their dates, and makes all folders.
void copy_build(const std::filesystem::path& from, const std::filesystem::path& to, const std::set<std::filesystem::path>& which);

// True if a file with this content is a program or a library.
bool is_compiled(std::string_view content);
// Copies a project, but not the folder `except`, no build folder, and none of the files in `without`.
void copy_source(const std::filesystem::path& from, const std::filesystem::path& to, const std::filesystem::path& except, const std::vector<std::filesystem::path>& without);

// The first compiler or CMake error in a log, on one line.
std::string first_error(const std::string& log);
// Ninja's reason if it stopped over the build plan itself. It then builds little or nothing, where Make
// builds whatever it can.
std::string ninja_gave_up(const std::string& log);

// The line that says the machine ran out of disk space or memory, or that the compiler itself
// crashed. Empty if none does.
std::string not_about_the_code(const std::string& log);

}  // namespace rsob

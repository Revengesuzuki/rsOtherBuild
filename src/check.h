#pragma once
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "compile_db.h"
#include "locate.h"
#include "settings.h"
#include "verdict.h"

namespace rsob {

struct Options {
    std::filesystem::path source;
    std::filesystem::path work = "rsotherbuild-work";
    std::vector<std::string> cmake_args;
    std::vector<std::string> only, skip;
    std::vector<std::string> targets;  // built besides "all"
    std::string cc, cxx, other_cc, other_cxx;
    int jobs = 0;
    int test_jobs = 1;
    int repeat = 3;
    int max_repeat_tests = 20;  // per setting
    double test_timeout = 120;
    double build_timeout = 0;
    bool keep = false;
    bool fast = false;    // several settings in one build first
    bool ccache = false;
    bool drop_objects = false;  // after each build, to save disk space
    double search_time = 600;   // for the files behind the findings of one setting, 0 for no search
};

struct Finding {
    std::string test;
    Kind kind = Kind::failure;
    double normal_seconds = 0;
    double changed_seconds = 0;
    int normal_passed = 0;   // out of `repeats`
    int changed_failed = 0;
    int repeats = 0;
    std::string output;      // end of what the test printed
    std::string reason;      // such as SEGFAULT, empty for a plain failure
    std::vector<std::string> command;
    // The setting's build has gaps, and the normal build passes the test with the same gaps.
    bool passes_with_gaps = false;
    Behind behind;
    int emulator_passed = 0;  // other-machine: out of `repeats`, a build for this machine in the emulator
    double emulator_seconds = 0;
    std::vector<std::string> also;  // other-machine: settings that have the same test among their findings
};

enum class Status {
    checked,
    not_applied,     // the project's own flags cancel it
    same_as_normal,  // the normal build already does this
    not_available,   // compiler, linker or CPU is missing
    not_configured,
    not_built,
    not_compared,  // other-library: no test passes in the build it is compared with
};

struct SettingResult {
    Setting setting;
    Status status = Status::checked;
    std::string note;
    std::string compiler;  // set for other-compiler and other-library
    Reach reach;
    int expected = 0;  // tests that pass in the normal build
    int ran = 0;
    int not_compared = 0;  // other-library: tests that already fail with Clang and libstdc++
    bool incomplete_build = false;
    std::string error;
    std::string reference_error;  // other-library: the first error of the build it is compared with
    std::vector<Finding> findings;
    std::vector<Finding> doubtful;         // failed, but not because of the setting as far as anyone can tell
    std::vector<std::string> passes_only_here;  // fail in the normal build every time, not a finding
    std::vector<std::string> passes_not_repeated;  // seen to pass here once, beyond max_repeat_tests
    std::vector<std::string> not_repeated; // over the limit of --max-repeat-tests
    std::vector<std::string> configure_command, build_command;
    std::vector<std::string> together;  // with --fast, the settings that shared this build
    double seconds = 0;

    bool complete() const { return status == Status::checked && ran == expected && !incomplete_build && not_repeated.empty() && doubtful.empty() && reach.applied == reach.files; }
};

struct Report {
    std::filesystem::path source;
    std::string compiler;
    std::string error;  // set when the normal build could not be used
    bool normal_incomplete = false;  // some files do not build in the normal build either
    std::string normal_error;
    std::string in_source;  // a file that the project puts into its source folder, so every build got a copy of that
    bool wrote_into_source = false;  // that only showed when the normal build or its tests had done it once
    bool copied = true;  // each build had its own copy of the source folder
    bool build_inside = false;  // no test passed until the build folder was inside a copy of the source folder
    size_t not_built_tests = 0;  // tests whose program is missing in the normal build
    Baseline baseline;
    std::vector<SettingResult> settings;
    double normal_seconds = 0;

    size_t findings() const;
    bool complete() const;
};

// Tells the reader about --target.
std::string not_built_hint(size_t tests);

using Progress = std::function<void(const std::string&)>;
Report check(const Options& o, const Progress& say);

}  // namespace rsob

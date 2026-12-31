#pragma once
#include <string>
#include <vector>

#include "junit.h"

namespace rsob {

enum class Kind {
    failure,   // passes in the normal build, fails with the setting, every time
    hang,      // quick in the normal build, never finishes with the setting
    too_slow,  // ran out of time, but it was slow to begin with
    unsteady,  // the repeats did not agree
    no_build,  // compiles in the normal build and not with the setting
    killed,    // ended by SIGKILL, which is what the system does when memory runs out
    not_started,    // the system did not find a shared library, so the program never ran
    two_libraries,  // fails, but its program loads libstdc++ besides libc++
    beyond_emulator,  // fails, but so it does in the emulator for this kind of machine
    with_sanitizer,   // fails, and its program has checks that go wrong with the libraries of some cross compilers
    not_emulated,     // starts programs of the other machine, and the system can't run those
    missing_parts,  // fails, but the build with the setting is not complete
};

bool is_finding(Kind k);

// A run that hit the limit counts as a hang only if the normal run needed a tenth of that time or less.
Kind judge(const std::vector<TestResult>& normal, const std::vector<TestResult>& changed);

// Splits the normal build's tests by two runs of the whole suite.
struct Baseline {
    std::vector<TestResult> steady;     // passed twice
    std::vector<std::string> failing;   // never passed
    std::vector<std::string> unsteady;  // passed once
    std::vector<std::string> not_run;
    double slowest = 0;
};
Baseline split_baseline(const std::vector<TestResult>& first, const std::vector<TestResult>& second);

// Steady tests that did not pass with the setting. `unchecked` gets the ones that did not run.
std::vector<TestResult> differences(const Baseline& base, const std::vector<TestResult>& changed, std::vector<std::string>& unchecked);

// Tests that never passed in the normal build and passed with the setting.
std::vector<std::string> newly_passing(const Baseline& base, const std::vector<TestResult>& changed);

// Seconds a test may take with a setting before it is stopped.
double limit_for(double slowest_normal, double ceiling);

}  // namespace rsob

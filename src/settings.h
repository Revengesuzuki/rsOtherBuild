#pragma once
#include <string>
#include <utility>
#include <vector>

namespace rsob {

enum class SettingId { dirty_heap, char_sign, stack_pattern, contraction, other_compiler, other_library, reverse_init, no_asserts, other_machine };

enum class Arch { x86_64, aarch64 };
#if defined(__aarch64__)
constexpr Arch this_arch = Arch::aarch64;
#else
constexpr Arch this_arch = Arch::x86_64;
#endif

struct Setting {
    SettingId id;
    std::string name;
    std::string about;                // one line for --list
    std::vector<std::string> flags;   // C and C++ compiler flags
    std::vector<std::string> ldflags;
    std::vector<std::pair<std::string, std::string>> env;  // for the test run
    bool rebuild = true;
    std::string elsewhere;            // name of the opposite setting on the other architecture
    std::vector<std::string> cxxflags = {};  // for C++ only
};

// char is signed and nothing is fused on x86-64, and it is the other way round on ARM,
// so two of the settings point in opposite directions.
const std::vector<Setting>& all_settings(Arch arch = this_arch);
// Takes the names of the other architecture as well, so that one command line works on both.
const Setting* find_setting(const std::string& name, Arch arch = this_arch);

// Same CPU instructions as fused-math, without fusing.
std::vector<std::string> fused_math_control_flags();

}  // namespace rsob

#pragma once
#include <string>
#include <utility>
#include <vector>

namespace rsob {

enum class SettingId { dirty_heap, unsigned_char, stack_pattern, fused_math, other_compiler, reverse_init };

struct Setting {
    SettingId id;
    std::string name;
    std::string about;                // one line for --list
    std::vector<std::string> flags;   // C and C++ compiler flags
    std::vector<std::string> ldflags;
    std::vector<std::pair<std::string, std::string>> env;  // for the test run
    bool rebuild = true;
};

const std::vector<Setting>& all_settings();
const Setting* find_setting(const std::string& name);

// Same CPU instructions as fused-math, without fusing.
std::vector<std::string> fused_math_control_flags();

}  // namespace rsob

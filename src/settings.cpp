#include "settings.h"

namespace rsob {

const std::vector<Setting>& all_settings() {
    static const std::vector<Setting> list = {
        {SettingId::dirty_heap, "dirty-heap", "memory from malloc is filled with a byte that is not zero", {}, {}, {{"GLIBC_TUNABLES", "glibc.malloc.perturb=165"}}, false},
        {SettingId::unsigned_char, "unsigned-char", "plain char is unsigned, as on ARM Linux", {"-funsigned-char"}, {}, {}},
        {SettingId::stack_pattern, "stack-pattern", "uninitialised local variables hold a pattern", {"-ftrivial-auto-var-init=pattern"}, {}, {}},
        {SettingId::fused_math, "fused-math", "a*b+c may be rounded once instead of twice", {"-march=x86-64-v3", "-ffp-contract=fast"}, {}, {}},
        {SettingId::other_compiler, "other-compiler", "Clang in place of GCC, or GCC in place of Clang", {}, {}, {}},
        {SettingId::reverse_init, "reverse-init", "globals in different files are set up in the opposite order", {}, {"-fuse-ld=lld", "-Wl,--shuffle-sections=.init_array*=-1"}, {}},
    };
    return list;
}

const Setting* find_setting(const std::string& name) {
    for (const auto& s : all_settings())
        if (s.name == name) return &s;
    return nullptr;
}

std::vector<std::string> fused_math_control_flags() { return {"-march=x86-64-v3", "-ffp-contract=off"}; }

}  // namespace rsob

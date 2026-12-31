#include "settings.h"

namespace rsob {
namespace {

std::vector<Setting> make(Arch arch) {
    const bool arm = arch == Arch::aarch64;
    Setting sign = {SettingId::char_sign, "unsigned-char", "plain char is unsigned, as on ARM Linux", {"-funsigned-char"}, {}, {}, true, "signed-char"};
    Setting math = {SettingId::contraction, "fused-math", "a*b+c may be rounded once instead of twice", {"-march=x86-64-v3", "-ffp-contract=fast"}, {}, {}, true, "split-math"};
    if (arm) {
        sign = {SettingId::char_sign, "signed-char", "plain char is signed, as on x86", {"-fsigned-char"}, {}, {}, true, "unsigned-char"};
        math = {SettingId::contraction, "split-math", "a*b+c is always rounded twice, as on older x86", {"-ffp-contract=off"}, {}, {}, true, "fused-math"};
    }
    return {
        {SettingId::dirty_heap, "dirty-heap", "memory from malloc is filled with a byte that is not zero", {}, {}, {{"GLIBC_TUNABLES", "glibc.malloc.perturb=165"}}, false, {}},
        sign,
        {SettingId::stack_pattern, "stack-pattern", "uninitialised local variables hold a pattern", {"-ftrivial-auto-var-init=pattern"}, {}, {}, true, {}},
        math,
        {SettingId::other_compiler, "other-compiler", "Clang in place of GCC, or GCC in place of Clang", {}, {}, {}, true, {}},
        {SettingId::other_library, "other-library", "the C++ standard library libc++ in place of libstdc++, with Clang", {}, {}, {}, true, {}, {"-stdlib=libc++"}},
        {SettingId::reverse_init, "reverse-init", "globals in different files are set up in the opposite order", {}, {"-fuse-ld=lld", "-Wl,--shuffle-sections=.init_array*=-1"}, {}, true, {}},
        {SettingId::no_asserts, "no-asserts", "assert() is compiled out, as in a CMake release build", {"-DNDEBUG"}, {}, {}, true, {}},
        {SettingId::other_machine, "other-machine", std::string("built for ") + (arm ? "x86-64" : "64-bit ARM") + " with a cross compiler, tests run in QEMU", {}, {}, {}, true, {}},
    };
}

}  // namespace

const std::vector<Setting>& all_settings(Arch arch) {
    static const std::vector<Setting> x86 = make(Arch::x86_64), arm = make(Arch::aarch64);
    return arch == Arch::aarch64 ? arm : x86;
}

const Setting* find_setting(const std::string& name, Arch arch) {
    for (const auto& s : all_settings(arch))
        if (s.name == name || (!name.empty() && s.elsewhere == name)) return &s;
    return nullptr;
}

std::vector<std::string> fused_math_control_flags() { return {"-march=x86-64-v3", "-ffp-contract=off"}; }

}  // namespace rsob

#pragma once
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "settings.h"

namespace rsob {

struct CompileCommand {
    std::string file;
    std::string output;
    std::vector<std::string> argv;
};

// C and C++ files of the project. Dependencies fetched into _deps are left out.
std::vector<CompileCommand> read_compile_db(const std::filesystem::path& build_dir);
std::vector<CompileCommand> parse_compile_db(std::string_view json);

// Tells whether a compiler with these -m flags has fused multiply-add.
using FmaProbe = std::function<bool(const std::string& compiler, const std::vector<std::string>& machine_flags)>;
bool ask_compiler_for_fma(const std::string& compiler, const std::vector<std::string>& machine_flags);

// How far a setting got: a later flag wins, so the project can cancel ours.
struct Reach {
    int files = 0;
    int applied = 0;
    int already = 0;      // the normal build does the same thing
    int missing = 0;      // our flag is not on the command line at all
    std::string blocker;  // the project's flag that won, if there is one
};

Reach measure_reach(SettingId id, const std::vector<CompileCommand>& normal, const std::vector<CompileCommand>& changed,
                    const std::string& wanted_c, const std::string& wanted_cxx, const FmaProbe& probe);

// Programs and shared libraries in the build tree, and how many of them LLD linked.
Reach measure_lld(const std::filesystem::path& build_dir);

// Files built without a sanitizer that brings its own malloc.
Reach measure_heap(const std::vector<CompileCommand>& normal);

}  // namespace rsob

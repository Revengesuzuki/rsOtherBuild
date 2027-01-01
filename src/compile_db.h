#pragma once
#include <filesystem>
#include <functional>
#include <optional>
#include <set>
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
// The compiler of the first C++ file, or nothing.
std::string cxx_compiler_of(const std::vector<CompileCommand>& commands);
std::set<std::string> cxx_compilers_of(const std::vector<CompileCommand>& commands);
std::vector<CompileCommand> parse_compile_db(std::string_view json);

// Tells whether a compiler with these flags fuses a*b+c. Empty when it could not be asked.
using FuseProbe = std::function<std::optional<bool>(const std::string& compiler, const std::vector<std::string>& flags, bool c_language)>;
std::optional<bool> ask_compiler_to_fuse(const std::string& compiler, const std::vector<std::string>& flags, bool c_language);

// The flag that has Clang build for another machine, or nothing.
std::string target_flag(const std::vector<std::string>& argv);

// How far a setting got: a later flag wins, so the project can cancel ours.
struct Reach {
    int files = 0;
    int applied = 0;
    int already = 0;      // the normal build does the same thing
    int missing = 0;      // our flag is not on the command line at all
    std::string blocker;  // the project's flag that won, if there is one
};

Reach measure_reach(const Setting& setting, const std::vector<CompileCommand>& normal, const std::vector<CompileCommand>& changed,
                    const std::string& wanted_c, const std::string& wanted_cxx, const FuseProbe& probe);

// Programs and shared libraries in the build tree, and how many of them LLD linked.
Reach measure_lld(const std::filesystem::path& build_dir, std::filesystem::file_time_type start);

// True if GCC's -flto leaves every object file without ordinary machine code. LLD can't link those.
bool only_gcc_lto(const std::vector<CompileCommand>& commands);

// Files built without a sanitizer that brings its own malloc.
Reach measure_heap(const std::vector<CompileCommand>& normal);

}  // namespace rsob

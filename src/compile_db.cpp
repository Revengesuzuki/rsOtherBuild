#include "compile_db.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <string_view>

#include "json.h"
#include "process.h"
#include "text.h"

namespace fs = std::filesystem;

namespace rsob {
namespace {

bool starts(std::string_view s, std::string_view p) { return s.substr(0, p.size()) == p; }

std::string compiler_of(const std::vector<std::string>& argv) {
    if (argv.empty()) return {};
    std::string name = fs::path(argv[0]).filename().string();
    bool launcher = name == "ccache" || name == "sccache" || name == "distcc";
    return launcher && argv.size() > 1 ? argv[1] : argv[0];
}

// A project can have a .c file compiled as C++, and then CMake uses the compiler for that.
bool is_c(const CompileCommand& c) { return fs::path(c.file).extension() == ".c" && fs::path(compiler_of(c.argv)).filename().string().find("++") == std::string::npos; }

template <class Match>
std::string last_flag(const std::vector<std::string>& argv, Match match) {
    std::string found;
    for (const auto& a : argv)
        if (match(a)) found = a;
    return found;
}

std::string char_flag(const std::vector<std::string>& argv) {
    return last_flag(argv, [](const std::string& a) {
        return a == "-funsigned-char" || a == "-fsigned-char" || a == "-fno-unsigned-char" || a == "-fno-signed-char";
    });
}
std::string init_flag(const std::vector<std::string>& argv) {
    return last_flag(argv, [](const std::string& a) { return starts(a, "-ftrivial-auto-var-init="); });
}
// Everything on the command line that can decide whether a*b+c is fused.
std::vector<std::string> math_flags(const std::vector<std::string>& argv) {
    std::vector<std::string> out;
    for (const auto& a : argv) {
        if (a == "-mllvm") continue;  // takes the next argument
        for (const char* p : {"-m", "-O", "-std=", "-ffp-", "-ffast-math", "-fno-fast-math", "-funsafe-math-optimizations", "-fno-unsafe-math-optimizations"})
            if (starts(a, p)) { out.push_back(a); break; }
    }
    return out;
}

struct State {
    bool on = false;
    std::string blocker;  // set when another flag turned it off
};

State contraction_state(const Setting& s, const CompileCommand& c, const FuseProbe& probe) {
    const std::string compiler = compiler_of(c.argv);
    const bool c_language = is_c(c), wanted = last_flag(s.flags, [](const std::string&) { return true; }) != "-ffp-contract=off";
    auto flags = math_flags(c.argv);
    auto works = [&](const std::vector<std::string>& f) { return probe(compiler, f, c_language) == std::optional<bool>(wanted); };
    if (works(flags)) return {true, ""};
    auto ours = [&](const std::string& f) { return std::find(s.flags.begin(), s.flags.end(), f) != s.flags.end(); };
    // the flag to name is the last one that makes the difference when it is taken away
    std::string last;
    for (size_t i = flags.size(); i-- > 0;) {
        if (ours(flags[i])) continue;
        if (last.empty()) last = flags[i];
        auto without = flags;
        without.erase(without.begin() + static_cast<long>(i));
        if (works(without)) return {false, flags[i]};
    }
    // nothing is fused without optimisation
    auto optimised = flags;
    optimised.push_back("-O2");
    if (works(optimised)) {
        std::string level = last_flag(flags, [](const std::string& f) { return starts(f, "-O"); });
        return {false, level.empty() ? "no optimisation" : level};
    }
    bool given = std::all_of(s.flags.begin(), s.flags.end(), [&](const std::string& f) { return std::find(flags.begin(), flags.end(), f) != flags.end(); });
    return {false, given ? last : ""};
}

State state_of(const Setting& s, const CompileCommand& c, const FuseProbe& probe) {
    switch (s.id) {
        case SettingId::char_sign: {
            std::string f = char_flag(c.argv);
            bool is_signed = f == "-fsigned-char" || f == "-fno-unsigned-char";
            bool on = !f.empty() && is_signed == (s.flags.at(0) == "-fsigned-char");
            return {on, on ? "" : f};
        }
        case SettingId::stack_pattern: {
            std::string f = init_flag(c.argv);
            bool on = f == "-ftrivial-auto-var-init=pattern";
            return {on, on ? "" : f};
        }
        case SettingId::no_asserts: {
            std::string f = last_flag(c.argv, [](const std::string& a) { return a == "-DNDEBUG" || starts(a, "-DNDEBUG=") || a == "-UNDEBUG"; });
            bool on = !f.empty() && f != "-UNDEBUG";
            return {on, on ? "" : f};
        }
        case SettingId::other_library: {
            std::string f = last_flag(c.argv, [](const std::string& a) { return starts(a, "-stdlib="); });
            bool on = f == "-stdlib=libc++";
            return {on, on ? "" : f};
        }
        case SettingId::contraction: return contraction_state(s, c, probe);
        default: return {};
    }
}

std::string output_of(const std::vector<std::string>& argv) {
    for (size_t i = 0; i + 1 < argv.size(); ++i)
        if (argv[i] == "-o") return argv[i + 1];
    return {};
}

}  // namespace

std::optional<bool> ask_compiler_to_fuse(const std::string& compiler, const std::vector<std::string>& flags, bool c_language) {
    static std::map<std::vector<std::string>, std::optional<bool>> known;
    std::vector<std::string> argv = {compiler};
    argv.insert(argv.end(), flags.begin(), flags.end());
    argv.insert(argv.end(), {"-w", "-S", "-o", "-", "-x", c_language ? "c" : "c++"});
    auto it = known.find(argv);
    if (it != known.end()) return it->second;
    const TempFile source;
    if (source.path().empty()) return std::nullopt;
    std::ofstream(source.path()) << "double calculate(double a, double b, double c) { return a * b + c; }\n";
    auto command = argv;
    command.push_back(source.path());
    std::string assembly = capture(command);
    std::optional<bool> fuses;
    if (assembly.find("calculate") != std::string::npos) fuses = assembly.find("fmadd") != std::string::npos;
    return known[argv] = fuses;
}

std::string cxx_compiler_of(const std::vector<CompileCommand>& commands) {
    for (const auto& c : commands)
        if (!is_c(c)) return compiler_of(c.argv);
    return {};
}

std::set<std::string> cxx_compilers_of(const std::vector<CompileCommand>& commands) {
    std::set<std::string> all;
    for (const auto& c : commands)
        if (!is_c(c)) all.insert(compiler_of(c.argv));
    return all;
}

std::vector<CompileCommand> parse_compile_db(std::string_view text) {
    std::vector<CompileCommand> out;
    Json db = Json::parse(text);
    for (const Json& e : db.array) {
        CompileCommand c;
        c.file = e["file"].string;
        std::string ext = fs::path(c.file).extension().string();
        static const std::set<std::string> known = {".c", ".C", ".CPP", ".cp", ".cc", ".cpp", ".cxx", ".c++", ".mpp", ".cppm", ".ccm", ".cxxm", ".c++m", ".ixx"};
        if (!known.count(ext) || c.file.find("/_deps/") != std::string::npos) continue;
        if (e["arguments"].type == Json::Type::array)
            for (const Json& a : e["arguments"].array) c.argv.push_back(a.string);
        else
            c.argv = shell_split(e["command"].string);
        c.output = output_of(c.argv);
        out.push_back(std::move(c));
    }
    return out;
}

std::vector<CompileCommand> read_compile_db(const fs::path& build_dir) {
    std::string text = read_file(build_dir / "compile_commands.json");
    return text.empty() ? std::vector<CompileCommand>() : parse_compile_db(text);
}

std::string target_flag(const std::vector<std::string>& argv) {
    return last_flag(argv, [](const std::string& a) { return starts(a, "--target="); });
}

Reach measure_reach(const Setting& setting, const std::vector<CompileCommand>& normal, const std::vector<CompileCommand>& changed,
                    const std::string& wanted_c, const std::string& wanted_cxx, const FuseProbe& probe) {
    std::map<std::pair<std::string, std::string>, const CompileCommand*> before;
    for (const auto& c : normal) before[{c.file, c.output}] = &c;
    Reach r;
    for (const auto& c : changed) {
        if (setting.id == SettingId::other_library && is_c(c)) continue;
        ++r.files;
        if (setting.id == SettingId::other_compiler || setting.id == SettingId::other_machine) {
            // for another machine, Clang stays the same and only gets a flag
            std::string used = compiler_of(c.argv);
            if (setting.id == SettingId::other_machine && !target_flag(c.argv).empty()) {
                ++r.applied;
                continue;
            }
            auto it = before.find({c.file, c.output});
            if (it != before.end() && compiler_of(it->second->argv) == used && (used == wanted_c || used == wanted_cxx)) ++r.already;
            else if (used == wanted_c || used == wanted_cxx) ++r.applied;
            else r.blocker = used;
            continue;
        }
        State now = state_of(setting, c, probe);
        if (!now.on) {
            if (now.blocker.empty()) ++r.missing; else r.blocker = now.blocker;
            continue;
        }
        auto it = before.find({c.file, c.output});
        if (it != before.end() && state_of(setting, *it->second, probe).on) ++r.already;
        else ++r.applied;
    }
    return r;
}

Reach measure_lld(const fs::path& build_dir, fs::file_time_type start) {
    Reach r;
    std::error_code ec;
    fs::recursive_directory_iterator it(build_dir, fs::directory_options::skip_permission_denied, ec), end;
    for (; it != end; it.increment(ec)) {
        if (ec) break;
        std::string name = it->path().filename().string();
        if (it->is_directory(ec) && !it->is_symlink(ec) && (name == "_deps" || name == "CMakeFiles")) {
            it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file(ec) || it->is_symlink(ec) || it->path().extension() == ".o" || it->last_write_time(ec) < start) continue;
        std::string data = read_file(it->path());
        // ELF type 2 is a program, 3 a shared library or a position independent program
        if (data.size() < 18 || data.compare(0, 4, "\x7f" "ELF") != 0 || (data[16] != 2 && data[16] != 3)) continue;
        ++r.files;
        if (data.find("Linker: ") != std::string::npos && data.find("LLD ") != std::string::npos) ++r.applied;
        else ++r.missing;
    }
    return r;
}

bool only_gcc_lto(const std::vector<CompileCommand>& commands) {
    return !commands.empty() && std::all_of(commands.begin(), commands.end(), [](const CompileCommand& c) {
        std::string lto = last_flag(c.argv, [](const std::string& a) { return starts(a, "-flto") || a == "-fno-lto"; });
        std::string fat = last_flag(c.argv, [](const std::string& a) { return a == "-ffat-lto-objects" || a == "-fno-fat-lto-objects"; });
        return starts(lto, "-flto") && fat != "-ffat-lto-objects";
    });
}

Reach measure_heap(const std::vector<CompileCommand>& normal) {
    Reach r;
    for (const auto& c : normal) {
        ++r.files;
        std::string f = last_flag(c.argv, [](const std::string& a) {
            return starts(a, "-fsanitize=") && (a.find("address") != a.npos || a.find("thread") != a.npos || a.find("memory") != a.npos || a.find("leak") != a.npos);
        });
        if (f.empty()) ++r.applied; else r.blocker = f;
    }
    return r;
}

}  // namespace rsob

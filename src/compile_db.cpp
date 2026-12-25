#include "compile_db.h"

#include <algorithm>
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

bool is_c(const std::string& file) { return fs::path(file).extension() == ".c"; }

std::string compiler_of(const std::vector<std::string>& argv) {
    if (argv.empty()) return {};
    std::string name = fs::path(argv[0]).filename().string();
    bool launcher = name == "ccache" || name == "sccache" || name == "distcc";
    return launcher && argv.size() > 1 ? argv[1] : argv[0];
}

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
std::string contract_flag(const std::vector<std::string>& argv) {
    return last_flag(argv, [](const std::string& a) { return starts(a, "-ffp-contract="); });
}
std::vector<std::string> machine_flags(const std::vector<std::string>& argv) {
    std::vector<std::string> out;
    for (const auto& a : argv)
        if (starts(a, "-m")) out.push_back(a);
    return out;
}

struct State {
    bool on = false;
    std::string blocker;  // set when another flag turned it off
};

State state_of(SettingId id, const CompileCommand& c, const FmaProbe& probe) {
    switch (id) {
        case SettingId::unsigned_char: {
            std::string f = char_flag(c.argv);
            bool on = f == "-funsigned-char" || f == "-fno-signed-char";
            return {on, on ? "" : f};
        }
        case SettingId::stack_pattern: {
            std::string f = init_flag(c.argv);
            bool on = f == "-ftrivial-auto-var-init=pattern";
            return {on, on ? "" : f};
        }
        case SettingId::fused_math: {
            std::string f = contract_flag(c.argv);
            // GCC does not fuse by default in the strict C modes
            std::string std_flag = last_flag(c.argv, [](const std::string& a) { return starts(a, "-std="); });
            if (f.empty() && is_c(c.file) && (starts(std_flag, "-std=c") || starts(std_flag, "-std=iso"))) return {};
            if (f == "-ffp-contract=off") return {false, f};
            auto m = machine_flags(c.argv);
            if (probe(compiler_of(c.argv), m)) return {true, ""};
            return {false, m.empty() ? "" : m.back()};
        }
        default: return {};
    }
}

std::string output_of(const std::vector<std::string>& argv) {
    for (size_t i = 0; i + 1 < argv.size(); ++i)
        if (argv[i] == "-o") return argv[i + 1];
    return {};
}

}  // namespace

bool ask_compiler_for_fma(const std::string& compiler, const std::vector<std::string>& flags) {
    static std::map<std::vector<std::string>, bool> known;
    std::vector<std::string> argv = {compiler};
    argv.insert(argv.end(), flags.begin(), flags.end());
    auto it = known.find(argv);
    if (it != known.end()) return it->second;
    auto key = argv;
    for (const char* a : {"-dM", "-E", "-x", "c", "/dev/null"}) argv.emplace_back(a);
    return known[key] = capture(argv).find("#define __FMA__ 1") != std::string::npos;
}

std::vector<CompileCommand> parse_compile_db(std::string_view text) {
    std::vector<CompileCommand> out;
    Json db = Json::parse(text);
    for (const Json& e : db.array) {
        CompileCommand c;
        c.file = e["file"].string;
        std::string ext = fs::path(c.file).extension().string();
        static const std::set<std::string> known = {".c", ".C", ".cc", ".cpp", ".cxx", ".c++", ".cppm", ".ixx"};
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

Reach measure_reach(SettingId id, const std::vector<CompileCommand>& normal, const std::vector<CompileCommand>& changed,
                    const std::string& wanted_c, const std::string& wanted_cxx, const FmaProbe& probe) {
    std::map<std::pair<std::string, std::string>, const CompileCommand*> before;
    for (const auto& c : normal) before[{c.file, c.output}] = &c;
    Reach r;
    for (const auto& c : changed) {
        ++r.files;
        if (id == SettingId::other_compiler) {
            std::string used = compiler_of(c.argv);
            if (used == wanted_c || used == wanted_cxx) ++r.applied;
            else r.blocker = used;
            continue;
        }
        State now = state_of(id, c, probe);
        if (!now.on) {
            if (now.blocker.empty()) ++r.missing; else r.blocker = now.blocker;
            continue;
        }
        auto it = before.find({c.file, c.output});
        if (it != before.end() && state_of(id, *it->second, probe).on) ++r.already;
        else ++r.applied;
    }
    return r;
}

Reach measure_lld(const fs::path& build_dir) {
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
        if (!it->is_regular_file(ec) || it->is_symlink(ec) || it->path().extension() == ".o") continue;
        std::string data = read_file(it->path());
        // ELF type 2 is a program, 3 a shared library or a position independent program
        if (data.size() < 18 || data.compare(0, 4, "\x7f" "ELF") != 0 || (data[16] != 2 && data[16] != 3)) continue;
        ++r.files;
        if (data.find("Linker: ") != std::string::npos && data.find("LLD ") != std::string::npos) ++r.applied;
        else ++r.missing;
    }
    return r;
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

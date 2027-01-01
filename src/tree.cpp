#include "tree.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <string_view>
#include <stdexcept>

#include "json.h"
#include "process.h"
#include "text.h"

namespace fs = std::filesystem;

namespace rsob {

std::vector<std::string> Tree::configure_command() const {
    std::vector<std::string> c = {"cmake", "-S", source.string(), "-B", dir.string(), "-G", generator,
                                  "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON", "-DBUILD_TESTING=ON",
                                  // or export(PACKAGE) would list our builds in the user's home folder, and other projects find them there
                                  "-DCMAKE_EXPORT_NO_PACKAGE_REGISTRY=ON", "-DCMAKE_EXPORT_PACKAGE_REGISTRY=OFF"};
    std::string own_type;
    for (const auto& a : cmake_args)
        if (a.rfind("-DCMAKE_BUILD_TYPE", 0) == 0 && a.find('=') != a.npos) own_type = a.substr(a.find('=') + 1);
    std::string type = "RELWITHDEBINFO", c_opt = "-O2", cxx_opt = "-O2";
    if (own_type.empty()) {
        // no NDEBUG here, or tests built on assert would check nothing
        c.push_back("-DCMAKE_BUILD_TYPE=RelWithDebInfo");
    } else {
        type.clear();
        for (char ch : own_type) type += static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        c_opt = cache(normal_dir, "CMAKE_C_FLAGS_" + type);
        cxx_opt = cache(normal_dir, "CMAKE_CXX_FLAGS_" + type);
    }
    const bool second_route = !config_flags.empty() || !cxx_config_flags.empty();
    if (own_type.empty() || second_route) {
        std::string extra, extra_cxx;
        for (const auto& f : config_flags) extra += " " + f;
        extra_cxx = extra;
        for (const auto& f : cxx_config_flags) extra_cxx += " " + f;
        c.push_back("-DCMAKE_C_FLAGS_" + type + "=" + c_opt + extra);
        c.push_back("-DCMAKE_CXX_FLAGS_" + type + "=" + cxx_opt + extra_cxx);
        // the project may choose another build type than the one it is asked for
        for (const std::string other : {"DEBUG", "RELEASE", "RELWITHDEBINFO", "MINSIZEREL"}) {
            if (!second_route || other == type) continue;
            for (const std::string language : {"C", "CXX"}) {
                std::string variable = "CMAKE_" + language + "_FLAGS_" + other;
                c.push_back("-D" + variable + "=" + cache(normal_dir, variable) + (language == "C" ? extra : extra_cxx));
            }
        }
    }
    c.push_back("-DCMAKE_C_COMPILER=" + cc);
    c.push_back("-DCMAKE_CXX_COMPILER=" + cxx);
    if (!launcher.empty())
        for (const char* language : {"C", "CXX"}) c.push_back(std::string("-DCMAKE_") + language + "_COMPILER_LAUNCHER=" + launcher);
    if (!cflags.empty()) c.push_back("-DCMAKE_C_FLAGS=" + join(cflags, " "));
    if (!cxxflags.empty()) c.push_back("-DCMAKE_CXX_FLAGS=" + join(cxxflags, " "));
    if (!ldflags.empty())
        for (const char* kind : {"EXE", "SHARED", "MODULE"}) c.push_back(std::string("-DCMAKE_") + kind + "_LINKER_FLAGS=" + join(ldflags, " "));
    c.insert(c.end(), cmake_args.begin(), cmake_args.end());
    return c;
}

std::vector<std::string> Tree::build_command() const {
    // keep going, so that one broken file does not hide the other tests
    std::vector<std::string> c = {"cmake", "--build", dir.string(), "-j", std::to_string(jobs)};
    if (!targets.empty()) { c.push_back("--target"); c.push_back("all"); }
    for (const auto& t : targets)
        if (t != "all") c.push_back(t);
    c.push_back("--");
    if (generator == "Ninja") { c.push_back("-k"); c.push_back("0"); }
    else c.push_back("-k");
    return c;
}

bool Tree::configure() const {
    Exit e = run({configure_command(), build_env, {}, log("configure"), build_timeout});
    late = e.timed_out;
    return e.ok();
}
bool Tree::build() const {
    Exit e = run({build_command(), build_env, {}, log("build"), build_timeout});
    late = e.timed_out;
    if (!keep_objects) drop_objects();
    return e.ok();
}

std::string Tree::log_text(const std::string& step) const { return without_colours(read_file(log(step))); }

std::string Tree::why(const std::string& step, const std::string& known) const {
    if (late) return "stopped after " + std::to_string(static_cast<int>(build_timeout)) + " s, the limit of --build-timeout";
    std::string text = log_text(step);
    if (std::string t = not_about_the_code(text); !t.empty()) return t;
    if (!known.empty()) {
        auto old = split_lines(known), lines = split_lines(text);
        std::set<std::string> seen(old.begin(), old.end()), files;
        // another compiler puts it in other words, so a file with an error in both is skipped as well
        auto file = [](const std::string& l) { return l.find("error: ") == l.npos ? std::string() : l.substr(0, l.find(':')); };
        for (const auto& l : old) files.insert(file(l));
        std::erase_if(lines, [&](const std::string& l) { return seen.count(l) > 0 || (!file(l).empty() && files.count(file(l)) > 0); });
        text = join(lines, "\n");
    }
    return first_error(text);
}

std::set<fs::path> Tree::made() const {
    std::set<fs::path> out;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec)) {
        if (ec) break;
        std::string file = it->path().filename().string();
        if (it->is_directory(ec) && (file == "CMakeFiles" || file == "Testing")) it.disable_recursion_pending();
        else if (!it->is_directory(ec) && file.rfind(".ninja_", 0) != 0) out.insert(it->path().lexically_relative(root));
    }
    return out;
}

// CMake keeps its object files in CMakeFiles/<target>.dir. Any other may be something a test reads.
static bool is_object(const fs::path& file) {
    std::string type = file.extension().string();
    if (type != ".o" && type != ".gch" && type != ".pch") return false;
    for (auto part = file.begin(); part != file.end(); ++part)
        if (*part == "CMakeFiles") return ++part != file.end() && part->extension() == ".dir";
    return false;
}

bool is_compiled(std::string_view content) { return content.substr(0, 4) == "\x7f" "ELF" || content.substr(0, 8) == "!<arch>\n"; }

static bool not_source(const fs::path& folder, const fs::path& except) {
    std::error_code ec;
    return fs::equivalent(folder, except, ec) || fs::exists(folder / "CMakeCache.txt", ec) || fs::exists(folder / ".rsotherbuild", ec);
}

Files files_in(const fs::path& folder, const fs::path& except) {
    static const std::set<std::string> kept_by_tools = {".git", ".cache", "__pycache__"};
    Files out;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec)) {
        if (ec) break;
        if (it->is_symlink(ec)) {
            out[it->path().lexically_relative(folder)] = {fs::read_symlink(it->path(), ec).string(), {}};
        } else if (it->is_directory(ec)) {
            if (kept_by_tools.count(it->path().filename().string()) > 0 || not_source(it->path(), except)) it.disable_recursion_pending();
        } else if (it->is_regular_file(ec)) {
            const auto size = it->file_size(ec);
            const auto date = it->last_write_time(ec);
            out[it->path().lexically_relative(folder)] = {std::to_string(size), date};
        }
    }
    return out;
}

static bool inside(const fs::path& p, const fs::path& folder) { return std::mismatch(folder.begin(), folder.end(), p.begin(), p.end()).first == folder.end(); }

// Follows the links in an absolute path, like fs::weakly_canonical, but also the ones that lead to something
// that is not there yet. Empty if the path can't lead anywhere, as with a circle or a ".." behind a file.
static fs::path follow(const fs::path& path) {
    std::vector<fs::path> open(path.begin(), path.end());
    std::reverse(open.begin(), open.end());
    fs::path at = "/";
    bool missing = false;
    for (int links = 0; !open.empty();) {
        const fs::path part = open.back();
        open.pop_back();
        if (part.empty() || part == ".") continue;
        if (part == "/") { at = part; continue; }
        if (part == "..") {
            if (missing) return {};
            at = at.parent_path();
            continue;
        }
        std::error_code ec;
        const auto type = missing ? fs::file_type::not_found : fs::symlink_status(at / part, ec).type();
        if (type == fs::file_type::symlink) {
            if (++links > 40) return {};
            const fs::path target = fs::read_symlink(at / part, ec);
            const std::vector<fs::path> parts(target.begin(), target.end());
            open.insert(open.end(), parts.rbegin(), parts.rend());
            continue;
        }
        missing = type == fs::file_type::not_found;
        if (!missing && type != fs::file_type::directory && !open.empty()) return {};
        at /= part;
    }
    return at;
}

// True if a relative link in `folder`, a folder below some top one, goes up past that top.
static bool climbs_out(const fs::path& folder, const fs::path& target) {
    long depth = std::distance(folder.begin(), folder.end());
    for (const auto& part : target) {
        if (part == "..") { if (--depth < 0) return true; }
        else if (part != "." && !part.empty()) ++depth;
    }
    return false;
}

// The file that a line of a makefile has a rule for. Empty if there is none.
static std::string make_target(const std::string& line) {
    std::string out;
    if (line.empty() || line[0] == '\t' || line[0] == '#') return out;
    for (size_t i = 0; i < line.size(); ++i) {
        const char next = i + 1 < line.size() ? line[i + 1] : '\0';
        if (line[i] == ':') return trim(out);
        if ((line[i] == '\\' && (next == ' ' || next == '#' || next == ':')) || (line[i] == '$' && next == '$')) ++i;
        out += line[i];
    }
    return {};
}

// A folder of our own, so that a question which the project itself asks CMake stays.
static constexpr const char* question = ".cmake/api/v1/query/client-rsotherbuild";

void Tree::ask_for_targets() const {
    fs::create_directories(dir / question);
    std::ofstream(dir / question / "codemodel-v2");
}

Tree::Targets Tree::read_targets() const {
    Targets out;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(dir / ".cmake/api/v1/reply", ec)) {
        if (e.path().filename().string().rfind("target-", 0) != 0) continue;
        try {
            const Json j = Json::parse(read_file(e.path()));
            Target t;
            t.name = j["name"].string;
            t.type = j["type"].string;
            t.objects = (fs::path(j["paths"]["build"].string) / "CMakeFiles" / (t.name + ".dir")).lexically_normal();
            for (const Json& a : j["artifacts"].array) t.files.push_back(a["path"].string);
            for (const Json& d : j["dependencies"].array) t.needs.push_back(d["id"].string);
            out[j["id"].string] = std::move(t);
        } catch (const std::runtime_error&) {
            continue;
        }
    }
    fs::remove_all(dir / question, ec);
    // the other builds have none
    if (fs::is_empty(dir / ".cmake/api/v1/query", ec)) fs::remove_all(dir / ".cmake", ec);
    return out;
}

std::vector<fs::path> Tree::will_write_into_source(const Targets& known, const fs::path& except, std::vector<fs::path>& elsewhere) const {
    std::vector<fs::path> out;
    const fs::path real = fs::canonical(source), real_except = fs::weakly_canonical(except), real_root = fs::canonical(root);
    auto look_at = [&](const std::string& written) {
        std::error_code ec;
        const fs::path file = fs::weakly_canonical(dir / written, ec);
        if (ec || inside(file, real_except)) return;
        if (inside(file, real)) out.push_back(file.lexically_relative(real));
        else if (!inside(file, real_root)) elsewhere.push_back(file);
    };
    if (generator == "Ninja") {
        const std::string all = capture({"ninja", "-C", dir.string(), "-t", "targets", "all"});
        // without this list, a file outside of the work folder could be replaced unnoticed
        if (all.empty()) throw std::runtime_error("Ninja did not say what the build writes, so nothing was built.");
        for (const auto& line : split_lines(all)) {
            size_t colon = line.rfind(": ");
            if (colon != line.npos && line.compare(colon, line.npos, ": phony") != 0) look_at(line.substr(0, colon));
        }
    } else {
        std::error_code ec;
        for (const auto& [id, t] : known)
            if (t.type != "OBJECT_LIBRARY")
                for (const auto& file : t.files) look_at(file.string());
        for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
            if (it->path().filename() == "build.make")
                for (const auto& line : split_lines(read_file(it->path())))
                    if (const std::string made = make_target(line); !made.empty()) look_at(made);
    }
    std::sort(out.begin(), out.end());
    return out;
}

void copy_source(const fs::path& from, const fs::path& to, const fs::path& except, const std::vector<fs::path>& without) {
    const fs::path real = fs::canonical(from);
    fs::create_directories(to);
    fs::path last = from;
    try {
        for (fs::recursive_directory_iterator it(from), end; it != end; ++it) {
            last = it->path();
            fs::path below = it->path().lexically_relative(from);
            if (it->is_symlink()) {
                // A link into the project has to lead into the copy, and one that leads out has to go on working.
                fs::path target = fs::read_symlink(it->path());
                const fs::path folder = real / below.parent_path(), way = (folder / target).parent_path(), full = follow(folder / target);
                if (full.empty()) continue;
                // A relative link that stays inside, and does not go over another link, is right in the copy as it is.
                if (target.is_absolute() || climbs_out(below.parent_path(), target) || follow(way) != (way.lexically_normal() / "").parent_path())
                    target = !inside(full, real) ? full : full == real ? to : to / full.lexically_relative(real);
                fs::create_symlink(target, to / below);
                continue;
            }
            if (it->is_directory()) {
                if (not_source(it->path(), except)) it.disable_recursion_pending();
                else fs::create_directory(to / below);
            } else if (it->is_regular_file() && std::find(without.begin(), without.end(), below) == without.end()) {
                fs::copy_file(it->path(), to / below);
                fs::last_write_time(to / below, it->last_write_time());
            }
        }
    } catch (const fs::filesystem_error& e) {
        throw std::runtime_error("Could not copy " + last.string() + ". Each build needs its own copy of this project. " + e.code().message());
    }
}

void copy_build(const fs::path& from, const fs::path& to, const std::set<fs::path>& which) {
    for (const auto& e : fs::recursive_directory_iterator(from))
        if (e.is_directory() && !e.is_symlink()) fs::create_directories(to / e.path().lexically_relative(from));
    for (const auto& f : which) {
        const auto type = fs::symlink_status(from / f).type();
        if (type == fs::file_type::symlink) fs::copy_symlink(from / f, to / f);
        if (type != fs::file_type::regular) continue;
        fs::copy_file(from / f, to / f);
        fs::last_write_time(to / f, fs::last_write_time(from / f));
    }
}

void Tree::drop_objects() const {
    std::error_code ec;
    std::vector<fs::path> found;
    for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec)) {
        if (ec) break;
        if (it->is_regular_file(ec) && !it->is_symlink(ec) && is_object(it->path().lexically_relative(dir))) found.push_back(it->path());
    }
    for (const auto& f : found) fs::remove(f, ec);
}

std::vector<fs::path> Tree::failed_outputs() const {
    std::vector<fs::path> out;
    for (const auto& line : split_lines(log_text("build"))) {
        if (line.rfind("FAILED: ", 0) != 0) continue;
        for (const auto& word : shell_split(line.substr(8)))
            if (word[0] != '[') out.push_back((dir / word).lexically_normal().lexically_relative(root));
    }
    return out;
}

bool Tree::has_objects() const {
    for (const auto& e : fs::recursive_directory_iterator(root))
        if (is_object(e.path().lexically_relative(root))) return true;
    return false;
}

std::set<fs::path> Tree::files(bool objects) const {
    std::set<fs::path> out;
    for (const auto& e : fs::recursive_directory_iterator(root)) {
        fs::path below = e.path().lexically_relative(root);
        if ((e.is_symlink() || !e.is_directory()) && (objects || !is_object(below))) out.insert(std::move(below));
    }
    return out;
}

std::vector<std::string> Tree::test_command(double timeout, int test_jobs, const std::string& test) const {
    std::vector<std::string> c = {"ctest", "--test-dir", (tests.empty() ? dir : dir / tests).string(), "-j", std::to_string(test_jobs), "--timeout", std::to_string(static_cast<int>(timeout))};
    if (test.empty()) return c;
    std::string pattern = cmake_regex_escape(test);
    if (auto it = needs.find(test); it != needs.end()) {
        std::vector<std::string> names;
        for (const auto& n : it->second) names.push_back(cmake_regex_escape(n));
        pattern = "(" + join(names, "|") + "|" + pattern + ")";
    }
    c.push_back("-R");
    c.push_back("^" + pattern + "$");
    return c;
}

std::vector<std::string> Tree::words_of(const std::string& test) const {
    std::vector<std::string> out;
    try {
        const Json all = Json::parse(capture({"ctest", "--test-dir", (tests.empty() ? dir : dir / tests).string(), "--show-only=json-v1"}));
        const auto it = needs.find(test);
        for (const Json& t : all["tests"].array)
            if (const std::string& other = t["name"].string; other == test || (it != needs.end() && it->second.count(other) > 0))
                for (const Json& word : t["command"].array) out.push_back(word.string);
    } catch (const std::runtime_error&) {
        out.clear();
    }
    return out;
}

void Tree::read_needs() {
    needs.clear();
    std::map<std::string, std::vector<std::string>> direct;
    try {
        Json all = Json::parse(capture({"ctest", "--test-dir", (tests.empty() ? dir : dir / tests).string(), "--show-only=json-v1"}));
        for (const Json& t : all["tests"].array)
            for (const Json& p : t["properties"].array)
                if (p["name"].string == "DEPENDS")
                    for (const Json& d : p["value"].array) direct[t["name"].string].push_back(d.string);
    } catch (const std::runtime_error&) {
        return;
    }
    for (const auto& [test, first] : direct) {
        std::set<std::string> found;
        auto open = first;
        while (!open.empty()) {
            std::string n = open.back();
            open.pop_back();
            if (n == test || !found.insert(n).second) continue;
            if (auto it = direct.find(n); it != direct.end()) open.insert(open.end(), it->second.begin(), it->second.end());
        }
        if (!found.empty()) needs[test] = std::move(found);
    }
}

std::optional<std::vector<TestResult>> Tree::run_tests(const Env& env, double timeout, int test_jobs, const std::string& test) const {
    fs::path xml = logs / (name + ".junit.xml");
    std::error_code ec;
    fs::remove(xml, ec);
    auto c = test_command(timeout, test_jobs, test);
    c.push_back("--output-junit");
    c.push_back(xml.string());
    // ctest applies the limit per test; its own exit code only says that something failed
    // It also keeps in memory what a test prints, and needs five times as much for a moment when the test is over.
    // One that never stops printing would use up all there is.
    run({c, env, {}, log("test"), 0, std::min(size_t{512} << 20, total_memory() / 16)});
    std::string text = read_file(xml);
    if (text.empty()) return std::nullopt;
    try {
        return parse_junit(text);
    } catch (const std::runtime_error&) {
        return std::nullopt;
    }
}

std::vector<fs::path> Tree::test_folders() const {
    std::vector<fs::path> found;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(dir, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (it->path().filename() != "CTestTestfile.cmake") continue;
        found.push_back(it->path().parent_path().lexically_relative(dir));
        if (found.back() == ".") return {fs::path()};
    }
    // a folder's own file already includes the ones below it
    std::sort(found.begin(), found.end());
    std::vector<fs::path> top;
    for (const auto& f : found) {
        if (!top.empty()) {
            fs::path below = f.lexically_relative(top.back());
            if (!below.empty() && *below.begin() != "..") continue;
        }
        top.push_back(f);
    }
    return top;
}

std::string Tree::cache(const fs::path& build_dir, const std::string& variable) {
    for (const auto& line : split_lines(read_file(build_dir / "CMakeCache.txt"))) {
        if (line.rfind(variable + ":", 0) != 0) continue;
        size_t eq = line.find('=');
        if (eq != std::string::npos) return line.substr(eq + 1);
    }
    return {};
}

std::vector<std::string> Tree::test_options_off() const {
    std::vector<std::string> out;
    for (const auto& line : split_lines(read_file(dir / "CMakeCache.txt"))) {
        size_t type = line.find(":BOOL=");
        if (type == std::string::npos || line[0] == '/' || line[0] == '#') continue;
        std::string option = line.substr(0, type), value = line.substr(type + 6);
        if (option.find("TEST") == option.npos || option.find("GTEST") != option.npos) continue;
        if (value == "OFF" || value == "0" || value == "NO" || value == "FALSE") out.push_back(option);
    }
    return out;
}

std::string first_error(const std::string& log) {
    auto lines = split_lines(log);
    std::string vague;
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string& l = lines[i];
        if (l.rfind("CMake Error", 0) == 0) {
            std::string text = trim(l);
            // the reason is on the next lines, indented
            for (size_t k = i + 1; k < lines.size() && k < i + 4; ++k)
                if (std::string t = trim(lines[k]); !t.empty()) text += " " + t;
            return printable(text.substr(0, 300));
        }
        // the compiler's own word on a failed link says nothing about the reason
        if (l.find("linker command failed") != l.npos || l.find("ld returned") != l.npos) {
            if (vague.empty()) vague = printable(trim(l).substr(0, 300));
            continue;
        }
        for (const char* mark : {"error: ", "Error: ", "undefined reference", "undefined symbol", "ld: cannot find ", "No rule to make target"})
            if (l.find(mark) != std::string::npos) return printable(trim(l).substr(0, 300));
    }
    return vague.empty() ? ninja_gave_up(log) : vague;
}

std::string ninja_gave_up(const std::string& log) {
    for (const auto& l : split_lines(log)) {
        if (l.rfind("ninja: error: ", 0) == 0) return printable(trim(l).substr(0, 300));
        if (l.rfind("ninja: build stopped: ", 0) != 0) continue;
        bool usual = false;
        for (const char* mark : {"subcommand failed", "cannot make progress", "interrupted"}) usual = usual || l.find(mark) != l.npos;
        if (!usual) return printable(trim(l).substr(0, 300));
    }
    return {};
}

std::string not_about_the_code(const std::string& log) {
    for (const auto& l : split_lines(log))
        for (const char* mark : {"No space left on device", "Disk quota exceeded", "Cannot allocate memory", "out of memory allocating", "Killed signal terminated program", "internal compiler error", "clang frontend command failed"})
            // " | " marks a quoted line of source, which may hold the same words
            if (l.find(mark) != std::string::npos && l.find(" | ") == std::string::npos) return printable(trim(l).substr(0, 300));
    return {};
}

}  // namespace rsob

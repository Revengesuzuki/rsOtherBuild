#include "tree.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <string_view>
#include <stdexcept>

#include "process.h"
#include "text.h"

namespace fs = std::filesystem;

namespace rsob {

std::vector<std::string> Tree::configure_command() const {
    std::vector<std::string> c = {"cmake", "-S", source.string(), "-B", dir.string(), "-G", generator,
                                  "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON", "-DBUILD_TESTING=ON"};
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
    if (own_type.empty() || !config_flags.empty()) {
        std::string extra = config_flags.empty() ? "" : " " + join(config_flags, " ");
        c.push_back("-DCMAKE_C_FLAGS_" + type + "=" + c_opt + extra);
        c.push_back("-DCMAKE_CXX_FLAGS_" + type + "=" + cxx_opt + extra);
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

std::string Tree::why(const std::string& step, const std::string& known) const {
    if (late) return "stopped after " + std::to_string(static_cast<int>(build_timeout)) + " s, the limit of --build-timeout";
    std::string text = read_file(log(step));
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

static bool not_source(const fs::path& folder, const fs::path& except) {
    std::error_code ec;
    return fs::equivalent(folder, except, ec) || fs::exists(folder / "CMakeCache.txt", ec);
}

std::vector<fs::path> written_since(const fs::path& folder, fs::file_time_type start, const fs::path& except) {
    std::vector<fs::path> out;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec)) {
        if (ec) break;
        if (it->is_symlink(ec)) continue;
        if (it->is_directory(ec)) {
            if (it->path().filename() == ".git" || not_source(it->path(), except)) it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file(ec) || it->last_write_time(ec) < start) continue;
        char head[8] = {};
        std::ifstream(it->path(), std::ios::binary).read(head, sizeof head);
        std::string_view magic(head, sizeof head);
        if (magic.substr(0, 4) == "\x7f" "ELF" || magic == "!<arch>\n") out.push_back(it->path().lexically_relative(folder));
    }
    std::sort(out.begin(), out.end());
    return out;
}

void copy_source(const fs::path& from, const fs::path& to, const fs::path& except, const std::vector<fs::path>& without) {
    fs::create_directories(to);
    for (fs::recursive_directory_iterator it(from), end; it != end; ++it) {
        fs::path below = it->path().lexically_relative(from);
        if (it->is_symlink()) { fs::copy_symlink(it->path(), to / below); continue; }
        if (it->is_directory()) {
            if (not_source(it->path(), except)) it.disable_recursion_pending();
            else fs::create_directory(to / below);
        } else if (it->is_regular_file() && std::find(without.begin(), without.end(), below) == without.end()) {
            fs::copy_file(it->path(), to / below);
            fs::last_write_time(to / below, it->last_write_time());
        }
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

bool Tree::has_objects() const {
    for (const auto& e : fs::recursive_directory_iterator(root))
        if (is_object(e.path().lexically_relative(root))) return true;
    return false;
}

std::set<fs::path> Tree::files() const {
    std::set<fs::path> out;
    for (const auto& e : fs::recursive_directory_iterator(root)) {
        fs::path below = e.path().lexically_relative(root);
        if ((e.is_symlink() || !e.is_directory()) && !is_object(below)) out.insert(std::move(below));
    }
    return out;
}

std::vector<std::string> Tree::test_command(double timeout, int test_jobs, const std::string& test) const {
    std::vector<std::string> c = {"ctest", "--test-dir", (tests.empty() ? dir : dir / tests).string(), "-j", std::to_string(test_jobs), "--timeout", std::to_string(static_cast<int>(timeout))};
    if (!test.empty()) { c.push_back("-R"); c.push_back("^" + cmake_regex_escape(test) + "$"); }
    return c;
}

std::optional<std::vector<TestResult>> Tree::run_tests(const Env& env, double timeout, int test_jobs, const std::string& test) const {
    fs::path xml = logs / (name + ".junit.xml");
    std::error_code ec;
    fs::remove(xml, ec);
    auto c = test_command(timeout, test_jobs, test);
    c.push_back("--output-junit");
    c.push_back(xml.string());
    // ctest applies the limit per test; its own exit code only says that something failed
    run({c, env, {}, log("test"), 0});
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
        for (const char* mark : {"error: ", "Error: ", "undefined reference", "undefined symbol", "ld: cannot find "})
            if (l.find(mark) != std::string::npos) return printable(trim(l).substr(0, 300));
    }
    return vague;
}

std::string not_about_the_code(const std::string& log) {
    for (const auto& l : split_lines(log))
        for (const char* mark : {"No space left on device", "Disk quota exceeded", "Cannot allocate memory", "out of memory allocating", "Killed signal terminated program", "internal compiler error", "clang frontend command failed"})
            // " | " marks a quoted line of source, which may hold the same words
            if (l.find(mark) != std::string::npos && l.find(" | ") == std::string::npos) return printable(trim(l).substr(0, 300));
    return {};
}

}  // namespace rsob

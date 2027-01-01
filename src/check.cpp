#include "check.h"

#include <fcntl.h>
#include <poll.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <thread>
#include <tuple>
#include <utility>

#include "process.h"
#include "text.h"
#include "tree.h"

namespace fs = std::filesystem;

namespace rsob {
namespace {

constexpr const char* marker = ".rsotherbuild";
constexpr const char* set_aside = "normal-set-aside";
constexpr const char* changed_aside = "changed-set-aside";
constexpr const char* library_control = "other-library-control";
constexpr const char* machine_control = "other-machine-control";
constexpr const char* keep_before_constructor = "-flifetime-dse=1";
constexpr const char* in_emulator = ".rsotherbuild-program";  // behind the name of a program that a script stands in for

// Fresh memory from the kernel is zero, so any other value comes from the C library.
constexpr const char* heap_probe = R"(#include <stdlib.h>
int main(void) {
    volatile unsigned char* volatile p = malloc(4096);
    return p && p[100] != 0 && p[100] == p[2000] && p[2000] == p[4000] ? 0 : 1;
}
)";

constexpr const char* library_probe = R"(#include <string>
#include <iostream>
int main(int argc, char**) { std::cout << std::to_string(argc); return 0; }
)";

double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

std::string env_or(const char* name, const std::string& other = {}) {
    const char* v = std::getenv(name);
    return v && *v ? v : other;
}

bool is_clang(const std::string& cxx) { return capture({cxx, "--version"}).find("clang") != std::string::npos; }

// Finds `name` or its highest numbered version, such as clang++-18.
std::string find_versioned(const std::string& name) {
    if (std::string p = find_program(name); !p.empty()) return p;
    for (int v = 40; v >= 10; --v)
        if (std::string p = find_program(name + "-" + std::to_string(v)); !p.empty()) return p;
    return {};
}

// g++-13 -> gcc-13, clang++ -> clang
std::string c_compiler_for(const std::string& cxx) {
    fs::path p(cxx);
    std::string n = p.filename().string();
    if (size_t i = n.find("clang++"); i != n.npos) n.replace(i, 7, "clang");
    else if (i = n.find("g++"); i != n.npos) n.replace(i, 3, "gcc");
    else if (n == "c++") n = "cc";
    else return {};
    return find_program((p.parent_path() / n).string());
}

bool cpu_has(std::initializer_list<const char*> wanted) {
    for (const auto& line : split_lines(read_file("/proc/cpuinfo"))) {
        if (line.rfind("flags", 0) != 0) continue;
        for (const char* w : wanted)
            if ((line + " ").find(" " + std::string(w) + " ") == std::string::npos) return false;
        return true;
    }
    return false;
}

// Takes -DNAME=value or -DNAME:TYPE=value out of the user's arguments, so that ours can be added to it.
std::string take(std::vector<std::string>& args, const std::string& name) {
    std::string value;
    std::erase_if(args, [&](const std::string& a) {
        if (a.rfind("-D" + name, 0) != 0) return false;
        size_t eq = a.find('=');
        char next = a.size() > 2 + name.size() ? a[2 + name.size()] : '\0';
        if (eq == a.npos || (next != '=' && next != ':')) return false;
        value = a.substr(eq + 1);
        return true;
    });
    return value;
}

std::vector<std::string> flags_of(std::vector<std::string>& args, const std::string& variable, const char* env) {
    std::string v = take(args, variable);
    if (v.empty()) v = env_or(env);
    return v.empty() ? std::vector<std::string>() : std::vector<std::string>{v};
}

template <class T>
void add(std::vector<T>& to, const std::vector<T>& from) { to.insert(to.end(), from.begin(), from.end()); }

// In front of the user's own flags, so that a later one of theirs still wins.
void add_before(std::vector<std::string>& to, const std::vector<std::string>& from) { to.insert(to.begin(), from.begin(), from.end()); }

std::string tail(const std::string& text, size_t lines) {
    auto all = split_lines(printable(trim(text)));
    if (all.size() > lines) all.erase(all.begin(), all.end() - static_cast<long>(lines));
    for (auto& l : all)
        if (l.size() > 300) l = printable(l.substr(0, 300)) + " [cut]";
    return join(all, "\n");
}

// The file a compiler error starts with, relative to the project.
std::string file_in_error(const std::string& error, const fs::path& source) {
    size_t colon = error.find(':');
    fs::path file = error.substr(0, colon);
    if (colon == error.npos || !file.has_extension() || error.find(' ') < colon) return "the project";
    if (!file.is_absolute()) return file.string();
    fs::path relative = file.lexically_relative(source);
    return relative.empty() || *relative.begin() == ".." ? file.string() : relative.string();
}

// The kind of machine that this one is not, as the names of its tools have it.
struct Machine {
    std::string cpu, triplet, loader, emulator;
};
const Machine& machine(bool other) {
    static const Machine x86 = {"x86_64", "x86_64-linux-gnu", "ld-linux-x86-64.so.2", "qemu-x86_64"}, arm = {"aarch64", "aarch64-linux-gnu", "ld-linux-aarch64.so.1", "qemu-aarch64"};
    return (this_arch == Arch::x86_64) == other ? arm : x86;
}

// Distributions name the static program with an ending of its own.
std::string find_emulator(const std::string& name) {
    const std::string p = find_program(name);
    return p.empty() ? find_program(name + "-static") : p;
}

std::string start_of(const fs::path& file) {
    char head[8] = {};
    std::ifstream(file, std::ios::binary).read(head, sizeof head);
    return {head, sizeof head};
}

std::string with_other_folder(std::string text, const std::string& from, const std::string& to) {
    for (size_t i = 0; (i = text.find(from, i)) != text.npos; i += to.size()) text.replace(i, from.size(), to);
    return text;
}

// Puts the folder `to` in place of `from` in an argument for CMake. Other paths may contain the same names.
std::string with_folder_replaced(const std::string& text, const std::vector<std::string>& from, const std::string& to) {
    std::string out;
    size_t start = 0;  // of the path that is being read
    for (size_t i = 0; i < text.size();) {
        const std::string before = text.substr(start, i - start);
        auto here = std::find_if(from.begin(), from.end(), [&](const std::string& f) {
            size_t end = i + f.size();
            return text.compare(i, f.size(), f) == 0 && (end == text.size() || std::string("/;:, \"'").find(text[end]) != std::string::npos);
        });
        // -I/folder and the like have their path right behind the option
        if (here != from.end() && (before.empty() || (before[0] == '-' && before.find('/') == before.npos))) {
            out += to;
            i += here->size();
            continue;
        }
        if (std::string("=;:, \"'").find(text[i]) != std::string::npos) start = i + 1;
        out += text[i++];
    }
    return out;
}

// The user's arguments for CMake, with "-D X=1" as "-DX=1". Throws at one that names a folder to build
// in or a project: CMake would work there, and that may be a build of the user's.
std::vector<std::string> cmake_arguments(const std::vector<std::string>& given) {
    static const std::set<std::string> short_ones = {"-D", "-U", "-C", "-G", "-T", "-A"}, long_ones = {"--toolchain", "--install-prefix", "--preset"};
    std::vector<std::string> out;
    for (size_t i = 0; i < given.size(); ++i) {
        const std::string& a = given[i];
        if (a.empty()) continue;
        const std::string option = a.substr(0, 2);
        if (option == "-B" || option == "-S" || option == "-H" || a[0] != '-')
            throw std::runtime_error("This argument can't go to cmake: " + a + ". rsotherbuild chooses the folders itself.");
        out.push_back(a);
        if (i + 1 == given.size()) break;
        if (short_ones.count(a) > 0) out.back() += given[++i];
        else if (long_ones.count(a) > 0) out.push_back(given[++i]);
    }
    return out;
}

class Checker {
public:
    Checker(const Options& o, const Progress& say) : o_(o), say_(say) {}
    Checker(const Checker&) = delete;
    Checker& operator=(const Checker&) = delete;
    ~Checker() {
        if (lock_ >= 0) close(lock_);
    }

    Report run() {
        Report r;
        r.source = o_.source;
        prepare();
        say_("the CMake files, build steps and tests of the project run with your rights and can change files outside of the work folder");
        double t0 = now();
        if (!normal(r)) return r;
        r.normal_seconds = now() - t0;
        if (o_.fast) together(r.baseline);
        for (const Setting& s : all_settings()) {
            if (!wanted(s)) continue;
            if (auto it = cleared_.find(s.name); it != cleared_.end()) {
                r.settings.push_back(it->second);
                continue;
            }
            say_(s.name);
            double t = now();
            SettingResult x = s.id == SettingId::other_library && !clang_ ? library_against_clang(s, r.baseline) : one(s, r.baseline);
            x.seconds = now() - t;
            r.settings.push_back(std::move(x));
        }
        for (SettingResult& x : r.settings) {
            if (x.setting.id != SettingId::other_machine) continue;
            for (Finding& f : x.findings)
                for (const SettingResult& s : r.settings)
                    if (&s != &x && std::any_of(s.findings.begin(), s.findings.end(), [&](const Finding& g) { return g.test == f.test; })) f.also.push_back(s.setting.name);
        }
        if (!o_.keep && r.findings() == 0) drop(base_);
        return r;
    }

private:
    // A build with Clang, and what other-library needs to know about it.
    struct Reference {
        Tree tree;
        std::optional<std::vector<TestResult>> results;
        std::set<fs::path> made;
        std::vector<CompileCommand> commands;
        bool incomplete = false;
        bool can_go = false;  // nobody needs it afterwards
        Status status = Status::checked;
        std::string error;
    };

    bool wanted(SettingId id) const {
        return std::any_of(all_settings().begin(), all_settings().end(), [&](const Setting& s) { return s.id == id && wanted(s); });
    }

    bool wanted(const Setting& s) const {
        auto in = [&](const std::vector<std::string>& v) { return std::find(v.begin(), v.end(), s.name) != v.end(); };
        return (o_.only.empty() || in(o_.only)) && !in(o_.skip);
    }

    void prepare() {
        auto args = cmake_arguments(o_.cmake_args);
        work_ = fs::absolute(o_.work).lexically_normal();
        if (!work_.has_filename()) work_ = work_.parent_path();
        // CMake takes the part of the path up to a semicolon for a file of its own, and overwrites it.
        if (work_.string().find(';') != std::string::npos) throw std::runtime_error("CMake can't build in " + work_.string() + ", because of the semicolon. Pick another folder with --work.");
        // Build folders are deleted without asking, so nothing of the user's may lie in the work folder.
        const fs::path project = fs::canonical(o_.source), real_work = fs::weakly_canonical(work_);
        // It takes a backslash for a slash, and would work in another folder.
        for (const std::string& p : {work_.string(), project.string(), fs::absolute(o_.source).string()})
            if (p.find('\\') != std::string::npos) throw std::runtime_error("CMake can't use the folder " + p + ", because of the backslash.");
        if (std::mismatch(real_work.begin(), real_work.end(), project.begin(), project.end()).first == real_work.end())
            throw std::runtime_error("The project lies in the work folder " + work_.string() + ", where old builds are deleted. Pick another folder with --work.");
        if (fs::exists(work_) && !fs::is_empty(work_) && !fs::exists(work_ / marker))
            throw std::runtime_error(work_.string() + " already has files that are not from rsotherbuild. Pick another folder with --work.");
        // A link could lead the deletes and writes below somewhere else. rsotherbuild makes none here.
        if (fs::exists(work_))
            for (const auto& e : fs::directory_iterator(work_))
                if (e.is_symlink() && !ours(e.path())) throw std::runtime_error(e.path().string() + " is a link, and rsotherbuild makes no links there. Delete it or pick another folder with --work.");
        fs::create_directories(work_);
        lock_ = open((work_ / marker).c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0644);
        if (lock_ < 0) throw std::runtime_error("Could not write to " + work_.string());
        if (flock(lock_, LOCK_EX | LOCK_NB) != 0) throw std::runtime_error(work_.string() + (errno == EWOULDBLOCK ? " is in use by another run." : " is on a file system that can't lock files.") + " Pick another folder with --work.");
        for (const auto& e : fs::directory_iterator(work_))
            if (ours(e.path())) fs::remove(e.path());
        for (const char* name : {set_aside, changed_aside}) {
            Tree left;  // behind, if the last run was stopped at a bad moment
            left.root = work_ / name;
            make_room(left);
        }
        fs::create_directories(work_ / "logs");
        std::ofstream(work_ / marker) << "Folder used by rsotherbuild. It can be deleted.\n";
        std::ofstream(work_ / ".gitignore") << "*\n";
        for (const auto& e : fs::directory_iterator(work_ / "logs")) fs::remove(e.path());

        std::string cxx = !o_.cxx.empty() ? o_.cxx : take(args, "CMAKE_CXX_COMPILER");
        std::string cc = !o_.cc.empty() ? o_.cc : take(args, "CMAKE_C_COMPILER");
        if (cxx.empty()) cxx = env_or("CXX");
        if (cc.empty()) cc = env_or("CC");
        if (cxx.empty()) cxx = !find_program("g++").empty() ? "g++" : "clang++";
        cxx_ = find_program(cxx);
        if (cxx_.empty()) throw std::runtime_error("C++ compiler not found: " + cxx);
        cc_ = cc.empty() ? c_compiler_for(cxx_) : find_program(cc);
        if (cc_.empty()) throw std::runtime_error("No C compiler found to go with " + cxx_ + ". Name one with --cc.");
        clang_ = is_clang(cxx_);

        source_ = fs::absolute(o_.source).lexically_normal();
        if (!source_.has_filename()) source_ = source_.parent_path();
        if (std::error_code ec; !fs::equivalent(source_, project, ec)) source_ = project;  // "link/.." is not where it seems to be
        base_.source = source_;
        base_.logs = work_ / "logs";
        base_.name = "normal";
        base_.cc = cc_;
        base_.cxx = cxx_;
        base_.cflags = flags_of(args, "CMAKE_C_FLAGS", "CFLAGS");
        base_.cxxflags = flags_of(args, "CMAKE_CXX_FLAGS", "CXXFLAGS");
        std::string ld = take(args, "CMAKE_EXE_LINKER_FLAGS");
        if (ld.empty()) ld = env_or("LDFLAGS");
        if (!ld.empty()) base_.ldflags = {ld};
        base_.generator = find_program("ninja").empty() ? "Unix Makefiles" : "Ninja";
        std::erase_if(args, [&](const std::string& a) {
            if (a.rfind("-G", 0) != 0) return false;
            base_.generator = a.substr(2);
            return true;
        });
        if (base_.generator != "Ninja" && base_.generator != "Unix Makefiles") throw std::runtime_error("rsotherbuild can only build with Ninja and Unix Makefiles, not with " + base_.generator + ".");
        generator_ = base_.generator;
        args_ = args;
        place(base_, "normal");
        base_.normal_dir = base_.dir;
        base_.targets = o_.targets;
        base_.jobs = o_.jobs > 0 ? o_.jobs : static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
        base_.build_timeout = o_.build_timeout;
        base_.keep_objects = !o_.drop_objects;
        // The logs are searched for English words. There is no translation into English, so compilers use their own words.
        base_.build_env = {{"LANGUAGE", "en"}};
        if (o_.ccache) {
            base_.launcher = find_program("ccache");
            if (base_.launcher.empty()) throw std::runtime_error("ccache was not found.");
            // the build folders differ only in their name, so let them share results
            base_.build_env.insert(base_.build_env.end(), {{"CCACHE_BASEDIR", work_.string()}, {"CCACHE_NOHASHDIR", "1"}});
        }
    }

    // The one kind of link that is made here, by find_files(). It stays if the run is stopped then.
    static bool ours(const fs::path& link) {
        std::error_code ec;
        const std::string name = link.filename().string();
        return fs::is_symlink(fs::symlink_status(link, ec)) && fs::read_symlink(link, ec) == "normal" && std::any_of(all_settings().begin(), all_settings().end(), [&](const Setting& s) { return s.name == name; });
    }

    void drop(const Tree& t) const {
        std::error_code ec;
        if (!fs::exists(work_ / marker) || t.root.parent_path() != work_) return;
        fs::remove_all(t.root, ec);
        if (!ec) return;
        // tests can leave folders behind that are read-only
        auto open = [](const fs::path& p) {
            std::error_code ignored;
            fs::permissions(p, fs::perms::owner_all, fs::perm_options::add, ignored);
        };
        if (!fs::is_directory(fs::symlink_status(t.root, ec))) return;
        open(t.root);
        for (fs::recursive_directory_iterator it(t.root, ec), end; !ec && it != end; it.increment(ec))
            if (fs::is_directory(it->symlink_status(ec))) open(it->path());
        fs::remove_all(t.root, ec);
    }

    // Before a build. Files of an earlier one would mix with it.
    void make_room(const Tree& t) const {
        drop(t);
        if (fs::exists(fs::symlink_status(t.root))) throw std::runtime_error("Could not delete " + t.root.string() + ", which an earlier run has left behind.");
    }

    // Gives a build its folder, and its own copy of the source if the project can be built in one. So whatever the
    // project writes to its source folder stays in the work folder.
    void place(Tree& t, const std::string& name) const {
        t.name = name;
        t.root = work_ / name;
        t.dir = copies_ ? t.root / "build" : t.root;
        if (!copies_) return;
        // some projects look for "../<their own name>"
        const std::string own = source_.filename().string();
        const bool usual = !own.empty() && own.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-+.") == own.npos && own[0] != '-';
        t.source = t.root / "source" / (usual ? own : "project");
        if (inside_) t.dir = t.source / (fs::exists(fs::symlink_status(source_ / "build")) ? "build-rsotherbuild" : "build");
        t.cmake_args = args_;
        for (auto& a : t.cmake_args) a = with_folder_replaced(a, {source_.string(), fs::canonical(source_).string()}, t.source.string());
    }

    bool configure(const Tree& t) const {
        copy_error_.clear();
        try {
            if (copies_ && !fs::exists(t.source)) copy_source(source_, t.source, work_, left_in_source_);
        } catch (const std::runtime_error& e) {
            if (&t == &base_) throw;
            copy_error_ = e.what();  // the disk may be full, and that is said for this setting only
            return false;
        }
        if (&t == &base_) t.ask_for_targets();
        return t.configure();
    }

    // The compile commands, with the paths of the user's own files.
    std::vector<CompileCommand> commands_of(const Tree& t) const {
        auto db = read_compile_db(t.dir);
        if (copies_)
            for (auto& c : db)
                if (c.file.rfind(t.source.string() + "/", 0) == 0) c.file.replace(0, t.source.string().size(), source_.string());
        return db;
    }

    // The log of the normal build, as if it had been done in the folder of `t`.
    std::string normal_log_for(const Tree& t) const {
        std::string text = base_.log_text("build");
        return copies_ ? with_other_folder(text, base_.root.string() + "/", t.root.string() + "/") : text;
    }

    void remove_logs() const {
        for (const auto& e : fs::directory_iterator(base_.logs)) fs::remove(e.path());
    }

    // Starts the normal build again, with or without a copy of the source.
    bool normal_again(Report& r, bool copies) {
        make_room(base_);
        r.copied = copies_ = copies;
        base_.source = source_;
        base_.cmake_args = args_;
        base_.generator = generator_;
        place(base_, "normal");
        base_.normal_dir = base_.dir;
        base_.tests.clear();
        remove_logs();
        return normal(r);
    }

    // For a project that needs something from outside of its folder. A build there is what the user does too, but
    // only the normal one may ever write to that folder.
    bool normal_in_place(Report& r) {
        in_place_ = true;
        left_in_source_.clear();
        r = Report();
        r.source = o_.source;
        return normal_again(r, false);
    }

    bool normal(Report& r) {
        say_(base_.generator == "Ninja" ? "normal build" : "normal build with Make");
        make_room(base_);
        r.compiler = trim(split_lines(capture({cxx_, "--version"}) + "\n").front());
        const Files before = copies_ ? Files() : files_in(source_, work_);
        auto changes_source = [&] {
            if (copies_) return false;
            const Files after = files_in(source_, work_);
            for (const auto& [file, state] : after) {
                auto old = before.find(file);
                if (old != before.end() && old->second == state) continue;
                if (r.in_source.empty()) r.in_source = file.string();
                // in a copy, a program that does not build must not be replaced by this one
                if (is_compiled(start_of(source_ / file))) left_in_source_.push_back(file);
            }
            for (const auto& [file, state] : before)
                if (r.in_source.empty() && after.count(file) == 0) r.in_source = file.string();
            return r.wrote_into_source = !r.in_source.empty();
        };
        bool configured = false;
        try {
            configured = configure(base_);
        } catch (const std::runtime_error&) {
            if (in_place_) throw;  // it can't be copied, and can't do without
        }
        if (!configured && !in_place_) return normal_in_place(r);
        if (!configured) {
            r.error = "The normal build does not configure. " + base_.why("configure") + "\nLog: " + base_.log("configure").string();
            if (!r.in_source.empty()) r.error += "\nIt was tried in a copy of the source folder, because the project changes " + r.in_source + " in that folder.";
            return false;
        }
        if (changes_source()) return normal_again(r, true);
        normal_db_ = commands_of(base_);
        // some projects name their compiler themselves
        if (std::string own = find_program(cxx_compiler_of(normal_db_)); !own.empty() && own != cxx_)
            if (std::string v = capture({own, "--version"}); !v.empty()) r.compiler = split_lines(v).front();
        auto folders = base_.test_folders();
        if (folders.size() == 1) base_.tests = folders[0];
        if (folders.size() > 1) {
            r.error = "Tests are registered in " + std::to_string(folders.size()) + " separate folders, such as " + folders[0].string() + " and " + folders[1].string() + ", and ctest can't see them from the top. Call enable_testing() in the top CMakeLists.txt, or check one of the folders if it is a project of its own.";
            return false;
        }
        std::vector<fs::path> elsewhere;
        targets_ = base_.read_targets();
        std::vector<fs::path> will_be_made;
        try {
            will_be_made = base_.will_write_into_source(targets_, copies_ ? base_.dir : work_, elsewhere);
        } catch (const std::runtime_error&) {
            if (base_.generator != "Ninja" || find_program("make").empty()) throw;
            base_.generator = "Unix Makefiles";
            remove_logs();
            return normal(r);
        }
        if (!elsewhere.empty()) {
            r.error = "The project puts " + elsewhere.front().string() + " outside of its folder. Every changed build would replace that, so nothing was built.";
            return false;
        }
        if (!copies_ && !will_be_made.empty()) {
            r.in_source = will_be_made.front().string();
            left_in_source_ = will_be_made;
            return normal_again(r, true);
        }
        // what an earlier build of the user's has left must not stand in for something that does not build
        for (const auto& file : will_be_made) fs::remove(base_.source / file);
        add(left_in_source_, will_be_made);
        r.normal_incomplete = !base_.build();
        if (std::string log = r.normal_incomplete && base_.generator == "Ninja" ? base_.log_text("build") : ""; !ninja_gave_up(log).empty() && not_about_the_code(log).empty() && !find_program("make").empty()) {
            base_.generator = "Unix Makefiles";
            remove_logs();
            return normal(r);
        }
        if (r.normal_incomplete && !in_place_ && !base_.late) return normal_in_place(r);
        r.normal_error = r.normal_incomplete ? base_.why("build") : "";
        if (changes_source()) return normal_again(r, true);
        made_ = base_.made();
        normal_incomplete_ = r.normal_incomplete;
        base_.read_needs();
        auto one = base_.run_tests({}, o_.test_timeout, o_.test_jobs);
        auto two = base_.run_tests({}, o_.test_timeout, o_.test_jobs);
        if (changes_source()) return normal_again(r, true);
        if (one && two) r.baseline = split_baseline(*one, *two);
        if (one) r.not_built_tests = static_cast<size_t>(std::count_if(one->begin(), one->end(), [](const TestResult& t) { return t.outcome == Outcome::not_run && t.output.find("Unable to find ") != std::string::npos; }));
        limit_ = limit_for(r.baseline.slowest, o_.test_timeout);
        if (r.baseline.steady.empty() && !in_place_ && one && !one->empty()) return normal_in_place(r);
        // Many tests look for their files in "..", because the build folder is usually made in the source folder.
        if (r.baseline.steady.empty() && !inside_ && one && std::any_of(one->begin(), one->end(), [](const TestResult& t) { return t.outcome == Outcome::failed; })) {
            inside_ = r.build_inside = true;
            return normal_again(r, true);
        }
        if (r.baseline.steady.empty()) {
            r.error = one && !one->empty() ? "No test passes twice in the normal build, so there is nothing to compare." : "CTest found no tests in the normal build.";
            if (auto off = base_.test_options_off(); (!one || one->empty()) && !off.empty())
                r.error += (off.size() == 1 ? " This option is off: " : " These options are off: ") + join(off, ", ") + ". Try -- -D" + off[0] + "=ON";
            if (inside_) r.error += " It was also tried with the build folder inside a copy of the source folder.";
            if (r.normal_incomplete) r.error += " The build had errors: " + r.normal_error;
            if (r.not_built_tests > 0) r.error += "\n" + not_built_hint(r.not_built_tests);
            r.error += "\nLogs: " + base_.logs.string();
            return false;
        }
        return true;
    }

    // Files of the normal build that this one did not make.
    bool lacks_something(const Tree& t) const {
        auto here = t.made();
        return !std::includes(here.begin(), here.end(), made_.begin(), made_.end());
    }

    // A test that fails where parts of the build are missing may only miss a program or a file. So
    // the normal build gets the same gaps: the whole suite runs in a copy of it that lacks the same
    // files, and so does each of `tests` on its own. The ones that still pass every time are returned,
    // because the gaps do not explain why they fail in `t`. The whole suite has to run, since a test
    // may read what an earlier one has left behind.
    std::set<std::string> pass_with_the_gaps_of(const Tree& t, const std::vector<std::string>& tests) const {
        std::set<std::string> out;
        fs::path whole = work_ / set_aside;
        fs::rename(base_.root, whole);
        try {
            Tree original = base_, copy = base_;
            original.root = whole;
            copy.name = "normal-with-gaps";
            auto all = original.files(), here = t.files();
            // A step that went wrong can leave a file behind that is there but not right.
            for (const auto& f : t.failed_outputs()) here.erase(f);
            std::erase_if(here, [&](const fs::path& f) { return all.count(f) > 0 && other_content(f, whole, t.root); });
            std::erase_if(all, [&](const fs::path& f) { return here.count(f) == 0; });
            copy_build(whole, copy.root, all);
            auto passed = [](const TestResult& r) { return r.outcome == Outcome::passed; };
            auto suite = copy.run_tests({}, o_.test_timeout, o_.test_jobs).value_or(std::vector<TestResult>());
            for (const auto& name : tests) {
                // two folders can have a test of the same name
                auto other = [&](const TestResult& r) { return r.name != name; };
                if (std::all_of(suite.begin(), suite.end(), other) || !std::all_of(suite.begin(), suite.end(), [&](const TestResult& r) { return other(r) || passed(r); })) continue;
                auto again = repeat(copy, {}, name, o_.test_timeout);
                if (std::all_of(again.begin(), again.end(), passed)) out.insert(name);
            }
            // A test that starts a build closes the gaps in the copy, and then the copy says nothing. No
            // object file was copied, so if there is one now, something was built.
            bool closed = copy.has_objects();
            for (const auto& f : made_) closed |= here.count(f) == 0 && fs::exists(fs::symlink_status(copy.root / f));
            if (closed) out.clear();
        } catch (const fs::filesystem_error&) {
            out.clear();  // no room for the copy, for example: then nothing is concluded
        }
        make_room(base_);
        fs::rename(whole, base_.root);
        return out;
    }

    // True for a file of data that a build step made differently. Programs, libraries and CMake's own
    // files always differ, and so does the name of the build folder.
    bool other_content(const fs::path& file, const fs::path& normal, const fs::path& changed) const {
        static const std::set<std::string> cmake = {"CMakeCache.txt", "CTestTestfile.cmake", "DartConfiguration.tcl", "Makefile", "build.ninja", "cmake_install.cmake", "compile_commands.json"};
        std::string name = file.filename().string();
        if (cmake.count(name) > 0 || name.rfind(".ninja_", 0) == 0) return false;
        // from gtest_discover_tests() and the like, and they name the emulator
        for (const std::string end : {"_tests.cmake", "_include.cmake"})
            if (name.size() > end.size() && name.compare(name.size() - end.size(), end.size(), end) == 0) return false;
        for (const auto& part : file)
            if (part == "CMakeFiles" || part == "Testing") return false;
        if (!fs::is_regular_file(fs::symlink_status(normal / file)) || !fs::is_regular_file(fs::symlink_status(changed / file))) return false;
        std::string a = read_file(normal / file), b = read_file(changed / file);
        if (a == b || (is_compiled(a) && is_compiled(b))) return false;
        return a != with_other_folder(b, changed.string(), base_.root.string());
    }

    // Three runs of one test, alone.
    std::vector<TestResult> repeat(const Tree& t, const Tree::Env& env, const std::string& test, double limit) const {
        std::vector<TestResult> out;
        for (int i = 0; i < o_.repeat; ++i) {
            auto got = t.run_tests(env, limit, 1, test);
            TestResult r;
            r.name = test;
            bool found = false;
            if (got)
                for (const auto& x : *got)
                    if (x.name == test && (!found || r.outcome == Outcome::passed)) { r = x; found = true; }
            out.push_back(std::move(r));
        }
        return out;
    }

    const std::vector<TestResult>& normal_repeat(const std::string& test) {
        auto it = repeats_.find(test);
        if (it == repeats_.end()) it = repeats_.emplace(test, repeat(base_, {}, test, o_.test_timeout)).first;
        return it->second;
    }

    static bool gave_up(SettingResult& x, Status s, const std::string& note) {
        x.status = s;
        x.note = note;
        return true;
    }

    // Things that rule a setting out before anything is built.
    bool unavailable(SettingResult& x, Tree& t) {
        switch (x.setting.id) {
            case SettingId::dirty_heap: {
                std::string old = env_or("GLIBC_TUNABLES");
                if (!old.empty()) x.setting.env[0].second = old + ":" + x.setting.env[0].second;
                fs::path source = work_ / "heap-probe.c", program = work_ / "heap-probe";
                std::ofstream(source) << heap_probe;
                if (!rsob::run({{cc_, source.string(), "-o", program.string()}, {}, {}, {}, 60}).ok())
                    return gave_up(x, Status::not_available, "a small C program to try it with did not build");
                bool fills = rsob::run({{program.string()}, x.setting.env, {}, {}, 20}).ok();
                fs::remove(source);
                fs::remove(program);
                if (!fills)
                    return gave_up(x, Status::not_available, "this C library does not fill new memory when asked");
                return false;
            }
            case SettingId::char_sign:
            case SettingId::no_asserts: return false;
            case SettingId::stack_pattern:
                if (!rsob::run({{cxx_, x.setting.flags[0], "-fsyntax-only", "-x", "c++", "/dev/null"}, {}, {}, {}, 60}).ok())
                    return gave_up(x, Status::not_available, "the compiler does not know " + x.setting.flags[0]);
                // GCC takes it that nothing is left of what the memory held before a constructor ran. With -O2 it then
                // drops the pattern in members that the constructor forgets.
                // Clang does not do that and stops at the flag. Some projects name their compiler themselves.
                {
                    auto compilers = cxx_compilers_of(normal_db_);
                    if (compilers.empty()) compilers.insert(cxx_);
                    if (std::all_of(compilers.begin(), compilers.end(), [](const std::string& c) { return rsob::run({{c, keep_before_constructor, "-fsyntax-only", "-x", "c++", "/dev/null"}, {}, {}, {}, 60}).ok(); }))
                        x.setting.cxxflags = {keep_before_constructor};
                }
                keeps_before_constructor_ = !x.setting.cxxflags.empty();
                return false;
            case SettingId::contraction:
                if (this_arch == Arch::x86_64 && !cpu_has({"fma", "avx2", "bmi1", "bmi2", "movbe", "f16c"})) return gave_up(x, Status::not_available, "this CPU has no fused multiply-add");
                return false;
            case SettingId::other_compiler: {
                const auto [cc, cxx] = second_compiler();
                if (cxx.empty() || cc.empty()) return gave_up(x, Status::not_available, std::string("no second compiler found, looked for ") + (o_.other_cxx.empty() ? (clang_ ? "g++" : "clang++") : o_.other_cxx.c_str()));
                if (is_clang(cxx) == clang_ && o_.other_cxx.empty()) return gave_up(x, Status::not_available, cxx + " is the same compiler under another name");
                t.cxx = cxx;
                t.cc = cc;
                x.compiler = cxx;
                x.note = trim(split_lines(capture({cxx, "--version"}) + "\n").front());
                return false;
            }
            case SettingId::other_library: {
                std::string cc = cc_, cxx = cxx_;
                if (!clang_) std::tie(cc, cxx) = second_compiler();
                if (cxx.empty() || cc.empty() || !is_clang(cxx)) return gave_up(x, Status::not_available, "Clang was not found");
                fs::path source = work_ / "library-probe.cpp", program = work_ / "library-probe";
                std::ofstream(source) << library_probe;
                auto command = x.setting.cxxflags;
                command.insert(command.begin(), cxx);
                add(command, {source.string(), "-o", program.string()});
                const bool works = rsob::run({command, {}, {}, {}, 60}).ok() && rsob::run({{program.string()}, {}, {}, {}, 20}).ok();
                fs::remove(source);
                fs::remove(program);
                if (!works) return gave_up(x, Status::not_available, "a small program does not build with " + cxx + " and libc++. On Ubuntu it is in the packages libc++-dev and libc++abi-dev");
                t.cxx = cxx;
                t.cc = cc;
                x.compiler = cxx;
                x.note = trim(split_lines(capture({cxx, "--version"}) + "\n").front()) + ", compared with a build by the same compiler with libstdc++";
                return false;
            }
            case SettingId::other_machine: return no_other_machine(x, t);
            case SettingId::reverse_init: {
                std::string lld = find_versioned("ld.lld");
                if (lld.empty()) return gave_up(x, Status::not_available, "ld.lld is not installed");
                if (!clang_ && only_gcc_lto(normal_db_)) return gave_up(x, Status::not_available, "the project uses -flto, and LLD can't link what GCC makes with it");
                if (fs::path(lld).filename() != "ld.lld") {
                    // compilers only look for the plain name
                    fs::path bin = work_ / "bin";
                    fs::create_directories(bin);
                    std::error_code ec;
                    fs::remove(bin / "ld.lld", ec);
                    fs::create_symlink(lld, bin / "ld.lld");
                    x.setting.ldflags.insert(x.setting.ldflags.begin(), "-B" + bin.string());
                }
                return false;
            }
        }
        return false;
    }

    // Looks for a cross compiler and QEMU, tries both, and sets up `t` for them. Returns true if that doesn't work.
    bool no_other_machine(SettingResult& x, Tree& t) {
        const Machine &here = machine(false), &there = machine(true);
        const std::string packages = ". On Ubuntu it is in the packages " + std::string(this_arch == Arch::x86_64 ? "g++-aarch64-linux-gnu" : "g++-x86-64-linux-gnu") + " and qemu-user-static";
        std::string cxx = cxx_, target;
        if (clang_) {
            target = "--target=" + there.triplet;
        } else {
            // the same version if there is one, so that a difference between versions isn't blamed on the machine
            const std::string version = trim(capture({cxx_, "-dumpversion"}));
            cxx = find_program(there.triplet + "-g++-" + version.substr(0, version.find('.')));
            if (cxx.empty()) cxx = find_program(there.triplet + "-g++");
            if (cxx.empty()) return gave_up(x, Status::not_available, there.triplet + "-g++ was not found" + packages);
        }
        const std::string cc = clang_ ? cc_ : c_compiler_for(cxx);
        if (cc.empty()) return gave_up(x, Status::not_available, "no C compiler found to go with " + cxx + packages);
        const std::string emulator = find_emulator(there.emulator);
        own_emulator_ = find_emulator(here.emulator);
        if (emulator.empty() || own_emulator_.empty()) return gave_up(x, Status::not_available, (emulator.empty() ? there : here).emulator + " was not found" + packages);

        // the folder that holds the C library for the other machine, as its programs expect it in "/"
        auto ask = [&](const std::string& what) {
            return trim(capture(clang_ ? std::vector<std::string>{cxx, target, what} : std::vector<std::string>{cxx, what}));
        };
        std::error_code ec;
        const fs::path loader = fs::canonical(ask("-print-file-name=" + there.loader), ec);
        std::string root = ec ? "/" : loader.parent_path().parent_path().string();
        if (root == "/usr") root = "/";
        const std::pair<std::string, std::string> for_programs = {"QEMU_LD_PREFIX", root};

        const fs::path source = work_ / "machine-probe.cpp", program = work_ / "machine-probe", said = work_ / "machine-probe.txt";
        std::ofstream(source) << library_probe;
        auto works = [&](const std::string& compiler, const std::string& flag, const std::string& qemu, const std::string& prefix) {
            std::vector<std::string> build = {compiler, source.string(), "-o", program.string()}, start = {program.string()};
            if (!flag.empty()) build.push_back(flag);
            if (!qemu.empty()) start.insert(start.begin(), qemu);
            if (!compiler.empty() && !rsob::run({build, {}, {}, {}, 60}).ok()) return false;
            fs::remove(said, ec);
            // Anything else it says would be taken for output of a test
            return rsob::run({start, {{"QEMU_LD_PREFIX", prefix}}, {}, said, 60}).ok() && read_file(said) == "1";
        };
        const bool there_works = works(cxx, target, emulator, root);
        const std::string complaint = printable(trim(split_lines(read_file(said) + "\n").front()).substr(0, 200));
        starts_others_ = there_works && works("", "", "", root);
        const bool here_works = there_works && works(cxx_, "", own_emulator_, "/");
        for (const auto& p : {source, program, said}) fs::remove(p, ec);
        if (!there_works || !here_works)
            return gave_up(x, Status::not_available, "a small program for " + (there_works ? here : there).cpu + " does not build with " + (there_works ? cxx_ : cxx) + " or does not run in QEMU" + (complaint.empty() || there_works ? "" : " without a complaint: " + complaint) + packages);

        t.cxx = cxx;
        t.cc = cc;
        x.setting.env = {for_programs};
        t.build_env.push_back(for_programs);
        // or pkg-config would name libraries of this machine
        t.build_env.push_back({"PKG_CONFIG_LIBDIR", "/usr/lib/" + there.triplet + "/pkgconfig:" + (fs::path(root) / "lib/pkgconfig").string() + ":/usr/share/pkgconfig"});
        machine_args_ = {"-DCMAKE_SYSTEM_NAME=Linux", "-DCMAKE_SYSTEM_PROCESSOR=" + there.cpu, "-DCMAKE_CROSSCOMPILING_EMULATOR=" + emulator, "-DCMAKE_FIND_ROOT_PATH_MODE_PROGRAM=NEVER"};
        if (clang_)
            for (const char* language : {"C", "CXX", "ASM"}) machine_args_.push_back(std::string("-DCMAKE_") + language + "_COMPILER_TARGET=" + there.triplet);
        if (root != "/") {
            machine_args_.push_back("-DCMAKE_FIND_ROOT_PATH=" + root);
            // Debian and Ubuntu keep the libraries of each machine in a folder of its own, and there CMake looks into the right one.
            // Elsewhere it would find those of this machine.
            if (!fs::is_directory("/usr/lib/" + here.triplet))
                for (const char* kind : {"LIBRARY", "INCLUDE", "PACKAGE"}) machine_args_.push_back(std::string("-DCMAKE_FIND_ROOT_PATH_MODE_") + kind + "=ONLY");
        }
        x.compiler = cxx + (clang_ ? " " + target : "");
        x.note = trim(split_lines(capture({cxx, "--version"}) + "\n").front()) + " for " + there.cpu + ", tests run in " + trim(split_lines(capture({emulator, "--version"}) + "\n").front());
        return false;
    }

    // A script takes the place of the program, so that it runs in the emulator whoever starts it. Nothing outside of the
    // build is touched.
    void put_in_emulator(const Tree& t, const fs::path& program) const {
        std::error_code ec;
        const fs::path real = fs::canonical(program, ec), root = fs::canonical(t.root);
        if (ec || std::mismatch(root.begin(), root.end(), real.begin(), real.end()).first != root.end() || !fs::is_regular_file(real)) return;
        // some tests name a library as an argument, and that has to stay
        const std::string head = start_of(real), name = real.filename().string();
        const size_t so = name.rfind(".so");
        const bool library = so != name.npos && name.find_first_not_of(".0123456789", so + 3) == name.npos;
        if (head.compare(0, 4, "\x7f" "ELF") != 0 || real.extension() == in_emulator || (fs::status(real).permissions() & fs::perms::owner_exec) == fs::perms::none || library) return;
        const fs::path moved = real.string() + in_emulator;
        fs::rename(real, moved);
        std::ofstream(real) << "#!/bin/sh\nexec " << shell_quote(own_emulator_) << " -L / -0 \"$0\" " << shell_quote(moved.string()) << " \"$@\"\n";
        fs::permissions(real, fs::status(moved).permissions());
    }

    // The normal build once more, set up as if it were for another machine, with its programs in the emulator for
    // this one. What fails there too fails because of the emulator, or because the project does something else when
    // it is not built for the machine at hand.
    const Tree& build_machine_control() {
        if (machine_control_) return *machine_control_;
        Tree t = base_;
        place(t, machine_control);
        make_room(t);
        // env stands in for the emulator as long as the build runs
        add_before(t.cmake_args, {"-DCMAKE_SYSTEM_NAME=Linux", "-DCMAKE_SYSTEM_PROCESSOR=" + machine(false).cpu, "-DCMAKE_CROSSCOMPILING_EMULATOR=" + find_program("env")});
        say_("other-machine: a build for this machine, to try the emulator with");
        if (configure(t)) {
            t.build();
            // every program, since a test may start one that no target of CMake makes
            std::vector<fs::path> files;
            for (const auto& e : fs::recursive_directory_iterator(t.root, fs::directory_options::skip_permission_denied))
                if (e.is_regular_file() && !e.is_symlink()) files.push_back(e.path());
            for (const auto& file : files) put_in_emulator(t, file);
        }
        machine_control_ = t;
        return *machine_control_;
    }

    // True if the test starts another program. Then it needs the system's help to have that run in the emulator.
    bool starts_another(const Tree& t, const Tree::Env& env, const std::string& test, double limit) const {
        const fs::path pipe = t.logs / "machine-calls";
        std::error_code ec;
        fs::remove(pipe, ec);
        if (mkfifo(pipe.c_str(), 0600) != 0) return true;
        const int fd = open(pipe.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) return true;
        // QEMU lists every system call. That can be a lot, so it is read right away and not kept.
        std::atomic<bool> done = false;
        bool any = false, starts = false;
        std::thread reader([&] {
            std::string end;
            char part[65536];
            for (;;) {
                const bool last = done;
                const ssize_t n = read(fd, part, sizeof part);
                if (n > 0) {
                    any = true;
                    end.append(part, static_cast<size_t>(n));
                    starts = starts || end.find(" execve") != end.npos;
                    end.erase(0, end.size() - std::min<size_t>(end.size(), 8));
                } else if (last) {
                    return;
                } else {
                    pollfd ready = {fd, POLLIN, 0};
                    poll(&ready, 1, 50);
                }
            }
        });
        auto listed = env;
        listed.push_back({"QEMU_STRACE", "1"});
        listed.push_back({"QEMU_LOG_FILENAME", pipe.string()});
        t.run_tests(listed, limit, 1, test);
        done = true;
        reader.join();
        close(fd);
        fs::remove(pipe, ec);
        // with no list at all, the test is a script or a program of this machine
        return !any || starts;
    }

    // A test that differs on the other machine. Only counts if the emulator is not the reason.
    void ask_the_emulator(Finding& f, const std::vector<TestResult>& changed, double limit) {
        const bool slow = f.kind == Kind::too_slow;
        if (!is_finding(f.kind) && !slow) return;
        const auto got = repeat(build_machine_control(), {}, f.test, limit);
        for (const auto& r : got) {
            f.emulator_passed += r.outcome == Outcome::passed;
            f.emulator_seconds = std::max(f.emulator_seconds, r.seconds);
        }
        if (f.emulator_passed != static_cast<int>(got.size())) f.kind = Kind::beyond_emulator;
        else f.kind = judge(got, changed);  // it was slow there as well
    }

    // Fills in the reason and returns true if the setting changed nothing.
    static bool nothing_changed(SettingResult& x) {
        const Reach& r = x.reach;
        if (r.applied > 0) return false;
        if (r.files == 0) return gave_up(x, Status::not_applied, x.setting.id == SettingId::reverse_init ? "the build links no program or library" : x.setting.id == SettingId::other_library ? "the project has no C++ files" : "no compile command to check it against");
        if (r.already == r.files) return gave_up(x, Status::same_as_normal, "the normal build already does this");
        if (!r.blocker.empty()) return gave_up(x, Status::not_applied, "the project uses " + r.blocker);
        return gave_up(x, Status::not_applied, "the project drops the flags it is given");
    }

    // With --fast, builds the settings that only add flags in one go. If every test still passes,
    // each of them is done. Otherwise nothing is concluded and they are built one by one.
    void together(const Baseline& base) {
        Tree t = base_;
        place(t, "together");
        std::vector<SettingResult> group;
        std::vector<std::string> names, flags, cxxflags;
        for (const Setting& s : all_settings()) {
            if (!wanted(s) || !s.rebuild || s.id == SettingId::other_compiler || s.id == SettingId::other_library || s.id == SettingId::other_machine) continue;
            // without asserts the tests would no longer notice what the other settings do
            if (s.id == SettingId::no_asserts) continue;
            SettingResult x;
            x.setting = s;
            if (unavailable(x, t)) continue;
            add(flags, s.flags);
            add(cxxflags, x.setting.cxxflags);
            add(t.ldflags, x.setting.ldflags);
            names.push_back(s.name);
            group.push_back(std::move(x));
        }
        if (group.size() < 2) return;
        say_("together: " + join(names, ", "));
        double t0 = now();
        add_before(t.cflags, flags);
        add_before(t.cxxflags, flags);
        add_before(t.cxxflags, cxxflags);
        make_room(t);
        bool ok = try_together(group, t, flags, cxxflags, base);
        for (auto& x : group) {
            if (!ok) break;
            x.together = names;
            x.expected = static_cast<int>(base.steady.size());
            x.ran = x.status == Status::checked ? x.expected : 0;
            x.configure_command = t.configure_command();
            x.build_command = t.build_command();
            x.seconds = (now() - t0) / static_cast<double>(group.size());
            cleared_.emplace(x.setting.name, std::move(x));
        }
        if (!o_.keep) drop(t);
    }

    bool try_together(std::vector<SettingResult>& group, Tree& t, const std::vector<std::string>& flags, const std::vector<std::string>& cxxflags, const Baseline& base) const {
        // true if a flag was lost on the way, which the second route may cure
        auto measure = [&] {
            auto db = commands_of(t);
            bool lost = false;
            for (auto& x : group) {
                if (x.setting.id == SettingId::reverse_init) continue;
                x.reach = measure_reach(x.setting, normal_db_, db, t.cc, t.cxx, ask_compiler_to_fuse);
                lost |= x.reach.applied == 0 && x.reach.missing > 0;
            }
            return lost;
        };
        if (!configure(t)) return false;
        if (measure()) {
            make_room(t);
            t.config_flags = flags;
            t.cxx_config_flags = cxxflags;
            if (!configure(t)) return false;
            measure();
        }
        if (!t.build() && !normal_incomplete_) return false;
        // before the tests run, because they may leave programs of their own behind
        for (auto& x : group)
            if (x.setting.id == SettingId::reverse_init) x.reach = measure_lld(t.root, fs::last_write_time(work_ / marker));
        auto results = t.run_tests({}, limit_, o_.test_jobs);
        std::vector<std::string> unchecked;
        if (!results || !differences(base, *results, unchecked).empty() || !unchecked.empty() || !newly_passing(base, *results).empty()) return false;
        for (auto& x : group)
            nothing_changed(x);
        return true;
    }

    SettingResult one(const Setting& s, const Baseline& base) {
        SettingResult x;
        x.setting = s;
        x.expected = static_cast<int>(base.steady.size());
        Tree t = base_;
        bool trouble = false;  // the build stopped for a reason that is not in the code
        if (unavailable(x, t)) return x;

        // without a rebuild, only the logs get another name
        t.name = s.name;
        if (s.rebuild) {
            place(t, s.name);
            make_room(t);
            add_before(t.cflags, s.flags);
            add_before(t.cxxflags, s.flags);
            add_before(t.cxxflags, x.setting.cxxflags);
            add(t.ldflags, x.setting.ldflags);
            if (s.id == SettingId::other_machine) add_before(t.cmake_args, machine_args_);
            bool ok = configure(t);
            bool from_commands = s.id != SettingId::reverse_init;
            auto measure = [&] { return measure_reach(s, normal_db_, commands_of(t), t.cc, t.cxx, ask_compiler_to_fuse); };
            if (ok && from_commands) {
                x.reach = measure();
                if (x.reach.applied == 0 && x.reach.missing > 0 && !(s.flags.empty() && x.setting.cxxflags.empty())) {
                    make_room(t);
                    t.config_flags = s.flags;
                    t.cxx_config_flags = x.setting.cxxflags;
                    ok = configure(t);
                    if (ok) x.reach = measure();
                }
            }
            x.configure_command = t.configure_command();
            x.build_command = t.build_command();
            if (!ok) {
                x.error = copy_error_.empty() ? t.why("configure") : copy_error_;
                keep_for_library(x, t, {}, {});
                gave_up(x, Status::not_configured, t.log("configure").string());
                return x;
            }
            if (from_commands && nothing_changed(x)) { finish(x, t); return x; }
            // errors that the normal build has as well are reported once, with that build
            if (!t.build() && (!normal_incomplete_ || lacks_something(t))) {
                x.incomplete_build = true;
                x.error = t.why("build", normal_incomplete_ ? normal_log_for(t) : "");
                trouble = t.late || !not_about_the_code(t.log_text("build")).empty();
                // On the other kind of machine the same code stops the build. Another compiler has
                // its own warnings and gaps, so for that one it is not a finding.
                if (s.id == SettingId::char_sign && !trouble && !normal_incomplete_ && !x.error.empty()) {
                    Finding f;
                    f.test = file_in_error(x.error, t.source);
                    f.kind = Kind::no_build;
                    f.output = x.error;
                    f.command = t.build_command();
                    x.findings.push_back(std::move(f));
                }
                if (s.id == SettingId::other_library)
                    if (const std::string e = missing_from_library(t.log_text("build")); !e.empty()) x.error = "it probably links a finished library that was built with libstdc++: " + e;
                if (x.error.empty()) x.error = "see " + t.log("build").string();
            }
            if (!from_commands) {
                x.reach = measure_lld(t.root, fs::last_write_time(work_ / marker));
                if ((x.reach.files > 0 || !x.incomplete_build) && nothing_changed(x)) { finish(x, t); return x; }
            }
        } else {
            x.reach = measure_heap(normal_db_);
            if (nothing_changed(x)) return x;
        }

        // an emulator is many times slower than the machine
        const double limit = s.id == SettingId::other_machine ? limit_for(base.slowest * 3, o_.test_timeout * 5) : limit_;
        const auto made = s.id == SettingId::other_compiler ? t.made() : std::set<fs::path>();
        auto results = t.run_tests(x.setting.env, limit, o_.test_jobs);
        keep_for_library(x, t, results, made);
        std::vector<std::string> unchecked;
        auto diff = differences(base, results.value_or(std::vector<TestResult>()), unchecked);
        x.ran = x.expected - static_cast<int>(unchecked.size());
        if (x.ran == 0) {
            if (!x.findings.empty()) return x;
            x.status = Status::not_built;
            if (x.error.empty()) x.error = t.why("build");
            if (x.error.empty()) x.error = "ctest ran none of the tests, see " + t.log("test").string();
            finish(x, t);
            return x;
        }

        std::vector<Finding> with_gaps;
        std::map<std::string, std::vector<TestResult>> failures;
        for (const auto& d : diff) {
            if (static_cast<int>(x.findings.size() + x.doubtful.size() + with_gaps.size()) >= o_.max_repeat_tests) {
                x.not_repeated.push_back(d.name);
                continue;
            }
            const auto& a = normal_repeat(d.name);
            auto b = repeat(t, x.setting.env, d.name, limit);
            failures[d.name] = b;
            Finding f;
            f.test = d.name;
            f.kind = judge(a, b);
            if (s.id == SettingId::other_library && is_finding(f.kind) && loads_both(t, d.name)) f.kind = Kind::two_libraries;
            f.repeats = o_.repeat;
            for (const auto& r : a) { f.normal_passed += r.outcome == Outcome::passed; f.normal_seconds = std::max(f.normal_seconds, r.seconds); }
            for (const auto& r : b) {
                f.changed_failed += r.outcome == Outcome::failed || r.outcome == Outcome::timed_out;
                f.changed_seconds = std::max(f.changed_seconds, r.seconds);
            }
            if (s.id == SettingId::other_machine) ask_the_emulator(f, b, limit);
            if (s.id == SettingId::other_machine && is_finding(f.kind) && checks_types(t, d.name)) f.kind = Kind::with_sanitizer;
            f.output = tail(b.back().outcome == Outcome::passed ? d.output : b.back().output, 30);
            f.reason = printable(b.back().reason);
            if (!x.setting.env.empty()) f.command.push_back("env");
            for (const auto& [k, v] : x.setting.env) f.command.push_back(k + "=" + v);
            add(f.command, t.test_command(limit, 1, d.name));
            f.command.push_back("--output-on-failure");
            (!is_finding(f.kind) ? x.doubtful : x.incomplete_build ? with_gaps : x.findings).push_back(std::move(f));
        }
        if (!with_gaps.empty()) {
            std::vector<std::string> names;
            for (const auto& f : with_gaps) names.push_back(f.test);
            // a build that was cut off can also hold files that are only half written
            auto fine = trouble ? std::set<std::string>() : pass_with_the_gaps_of(t, names);
            for (auto& f : with_gaps) {
                f.passes_with_gaps = fine.count(f.test) > 0;
                if (!f.passes_with_gaps) f.kind = Kind::missing_parts;
                (f.passes_with_gaps ? x.findings : x.doubtful).push_back(std::move(f));
            }
        }
        if (s.id == SettingId::other_machine && !starts_others_)
            std::erase_if(x.findings, [&](Finding& f) {
                if (!starts_another(t, x.setting.env, f.test, limit)) return false;
                f.kind = Kind::not_emulated;
                x.doubtful.push_back(std::move(f));
                return true;
            });
        // The mistake can sit in the normal build: a test that always fails there and always passes here.
        for (const auto& name : newly_passing(base, results.value_or(std::vector<TestResult>()))) {
            if (static_cast<int>(x.passes_only_here.size()) >= o_.max_repeat_tests) {
                x.passes_not_repeated.push_back(name);
                continue;
            }
            auto passed = [](const TestResult& r) { return r.outcome == Outcome::passed; };
            const auto& a = normal_repeat(name);
            auto b = repeat(t, x.setting.env, name, limit);
            if (std::none_of(a.begin(), a.end(), passed) && std::all_of(b.begin(), b.end(), passed)) x.passes_only_here.push_back(name);
        }
        find_files(x, t, failures);
        if (this_arch == Arch::x86_64 && s.id == SettingId::contraction && !x.findings.empty()) blame_fusing(x, t);
        finish(x, t);
        return x;
    }

    // Names the source files behind each finding, by linking object files of `t` into a copy of the normal build.
    void find_files(SettingResult& x, const Tree& t, const std::map<std::string, std::vector<TestResult>>& failures) {
        if (!x.setting.rebuild || x.setting.id == SettingId::reverse_init || o_.search_time <= 0) return;
        if (x.setting.id == SettingId::other_library || x.setting.id == SettingId::other_machine) {
            for (Finding& f : x.findings) f.behind.why_not = "object files made for two " + std::string(x.setting.id == SettingId::other_library ? "standard libraries" : "kinds of machine") + " can't be linked together";
            return;
        }
        std::vector<Finding*> open;
        for (auto& f : x.findings)
            if (failures.count(f.test) > 0) open.push_back(&f);
        if (open.empty()) return;
        auto give_up = [&](const std::string& why) {
            for (Finding* f : open)
                if (!f->behind.found() && f->behind.why_not.empty()) f->behind.why_not = why;
        };
        if (o_.drop_objects) return give_up("the search needs the object files, and --drop-objects deletes them");
        say_(x.setting.name + ": looking for the source files behind " + std::to_string(open.size()) + (open.size() == 1 ? " finding" : " findings"));
        const fs::path normal = work_ / set_aside, changed = work_ / changed_aside;
        fs::rename(base_.root, normal);
        fs::rename(t.root, changed);
        try {
            Tree copy = base_;
            copy.name = "mixed";
            copy_build(normal, copy.root, base_like(normal).files(true));
            // Object files can hold the name of their build folder. In this copy they have to lead to the copy,
            // or a test would get programs and libraries from the other build past the search.
            fs::create_directory_symlink(copy.root.filename(), t.root);
            Mix mix(*this, x.setting.id, copy, normal, changed, base_.dir.lexically_relative(base_.root), t.dir.lexically_relative(t.root));
            for (Finding* f : open) f->behind = mix.search(f->test, failures.at(f->test));
        } catch (const fs::filesystem_error& e) {
            give_up("no copy of the normal build could be made or changed: " + e.code().message());
        } catch (const std::runtime_error& e) {
            give_up(e.what());
        }
        std::error_code ec;
        if (fs::is_symlink(fs::symlink_status(t.root, ec))) fs::remove(t.root, ec);
        make_room(base_);
        fs::rename(changed, t.root);
        fs::rename(normal, base_.root);
    }

    static Tree base_like(const fs::path& root) {
        Tree t;
        t.root = root;
        return t;
    }

    // A copy of the normal build in which any of the object files can be the ones of a setting.
    class Mix {
    public:
        Mix(const Checker& c, SettingId setting, const Tree& copy, const fs::path& normal, const fs::path& changed, const fs::path& normal_dir, const fs::path& changed_dir)
            : c_(c), setting_(setting), copy_(copy), normal_(normal / normal_dir), changed_(changed / changed_dir), end_(now() + c.o_.search_time) {
            for (auto& o : read_objects(copy.dir)) {
                if (!fs::is_regular_file(normal_ / o.file) || !fs::is_regular_file(changed_ / o.file) || read_file(normal_ / o.file) == read_file(changed_ / o.file)) continue;
                // A source file that a program has written differently. Its object is always compiled from what the
                // copy holds, and the file to name is the one behind that program.
                const fs::path source = fs::path(o.source).lexically_relative(copy.root);
                if (!source.empty() && *source.begin() != ".." && c.other_content(source, normal, changed)) continue;
                objects_.push_back(std::move(o));
            }
            made_from_.resize(objects_.size(), From::normal);
            for (const auto& o : objects_) dates_.push_back(fs::last_write_time(copy_.dir / o.file));
        }

        Behind search(const std::string& test, const std::vector<TestResult>& failure) {
            Behind out;
            // Only what the test's program is made of, if that is enough to make it fail.
            targets_ = c_.programs_of(copy_, test);
            Parts parts = parts_of(targets_);
            try {
                const bool can_cure = setting_ == SettingId::stack_pattern;
                std::optional<Trial> first;  // with all of `parts` changed
                auto run = [&](const Parts& changed, const Parts& cured) {
                    if (first && changed == parts) return *std::exchange(first, std::nullopt);
                    return trial(changed, can_cure ? cured : Parts(), test, failure);
                };
                if (!targets_.empty() && !parts.empty()) {
                    const Trial narrow = run(parts, {});
                    if (narrow == Trial::fails) first = narrow;
                    else targets_.clear();
                } else {
                    targets_.clear();
                }
                if (targets_.empty()) parts = parts_of({});
                out.files = parts.size();
                Search s = answer_of_another(parts, run);
                if (s.groups.empty()) s = find_groups(parts, run, c_.o_.repeat, can_cure);
                if (s.groups.empty()) out.why_not = s.why_not + (trouble_.empty() ? "" : ". " + trouble_);
                else answers_.push_back(s.groups);
                for (const Parts& g : s.groups) {
                    out.groups.emplace_back();
                    for (size_t p : g) out.groups.back().push_back(name_of(p));
                }
            } catch (const Stop& s) {
                out.why_not = s.why;
            }
            trouble_.clear();
            return out;
        }

    private:
        struct Stop { std::string why; };

        // Tests often fail for the same reason, so what was found for an earlier one is tried first.
        Search answer_of_another(const Parts& parts, const Run& run) const {
            for (const auto& groups : answers_) {
                Parts rest = parts, all;
                bool fits = true;
                auto always = [&](const Parts& p, const Parts& cured, Trial wanted) {
                    for (int i = 0; i < c_.o_.repeat; ++i)
                        if (run(p, cured) != wanted) return false;
                    return true;
                };
                for (const Parts& g : groups) {
                    fits = fits && std::includes(parts.begin(), parts.end(), g.begin(), g.end()) && always(g, {}, Trial::fails);
                    for (size_t p : g) rest.erase(p);
                    all.insert(g.begin(), g.end());
                }
                // it may take only some of them this time
                for (const Parts& g : groups)
                    for (size_t p : g) {
                        Parts fewer = g;
                        fewer.erase(p);
                        fits = fits && (fewer.empty() || run(fewer, {}) != Trial::fails);
                    }
                if (fits && always(rest, all, Trial::passes)) return {groups, {}};
            }
            return {};
        }

        // The objects that go into these targets, or all.
        Parts parts_of(const std::set<std::string>& targets) const {
            Parts out;
            std::set<std::string> seen;
            std::set<fs::path> folders;
            std::vector<std::string> open(targets.begin(), targets.end());
            while (!open.empty()) {
                const std::string id = open.back();
                open.pop_back();
                auto it = c_.targets_.find(id);
                if (it == c_.targets_.end() || !seen.insert(id).second) continue;
                folders.insert(it->second.objects);
                add(open, it->second.needs);
            }
            for (size_t i = 0; i < objects_.size(); ++i) {
                bool in = targets.empty();
                for (fs::path f = objects_[i].file.parent_path(); !in && !f.empty(); f = f.parent_path()) in = folders.count(f) > 0;
                if (in) out.insert(i);
            }
            return out;
        }

        Trial trial(const Parts& changed, const Parts& cured, const std::string& test, const std::vector<TestResult>& failure) {
            double left = end_ - now();
            stop_in_time(left);
            std::set<fs::path> folders;
            for (size_t i = 0; i < objects_.size(); ++i)
                if (const From want = changed.count(i) > 0 ? From::setting : cured.count(i) > 0 ? From::cure : From::normal; want != made_from_[i]) place(i, want, folders);
            auto command = copy_.build_command();
            if (!targets_.empty()) {
                command = {"cmake", "--build", copy_.dir.string(), "-j", std::to_string(copy_.jobs), "--target"};
                for (const auto& id : targets_) command.push_back(c_.targets_.at(id).name);
            }
            const fs::path log = copy_.log("build");
            for (int round = 0;; ++round) {
                forget_what_is_made_from(folders);
                folders.clear();
                fs::remove(log);
                left = end_ - now();
                const Exit e = rsob::run({command, copy_.build_env, {}, log, std::max(1.0, copy_.build_timeout > 0 ? std::min(left, copy_.build_timeout) : left)});
                if (now() >= end_) stop_in_time(0);
                if (!e.ok() && !(targets_.empty() && c_.normal_incomplete_)) {
                    trouble_ = "The build of a mix stopped: " + (e.timed_out ? std::string("it took too long") : first_error(copy_.log_text("build")));
                    return Trial::other;
                }
                // A program that writes source files may have been exchanged. Then those files are written and compiled
                // again, which is right, but not for the objects that have to come from the setting.
                size_t again = objects_.size();
                for (size_t i = 0; i < objects_.size(); ++i) {
                    std::error_code ec;
                    const auto date = fs::last_write_time(copy_.dir / objects_[i].file, ec);
                    if (ec || date == dates_[i]) continue;
                    dates_[i] = date;
                    made_again_.insert(i);
                    if (made_from_[i] == From::normal) continue;
                    place(i, made_from_[i], folders);
                    again = i;
                }
                if (again == objects_.size()) break;
                if (round == 3) throw Stop{"the build compiles " + name_of(again) + " again every time, so object files can't be exchanged"};
            }
            const auto got = copy_.run_tests({}, c_.limit_, 1, test);
            TestResult r;
            bool found = false;
            for (const auto& x : got.value_or(std::vector<TestResult>()))
                if (x.name == test && (!found || r.outcome == Outcome::passed)) { r = x; found = true; }
            if (r.outcome == Outcome::passed) return Trial::passes;
            return std::any_of(failure.begin(), failure.end(), [&](const TestResult& f) { return f.outcome == r.outcome && f.reason == r.reason; }) ? Trial::fails : Trial::other;
        }

        void stop_in_time(double left) const {
            if (left <= 0) throw Stop{"the search took longer than " + std::to_string(static_cast<int>(c_.o_.search_time)) + " s, the limit of --search-time"};
        }

        enum class From { normal, setting, cure };

        // Compiles a file so that its variables start as zero and not as what the stack holds. Then it does not
        // read what files built with stack-pattern have left there.
        void compile_with_zeros(const Object& o, const fs::path& to) const {
            std::vector<std::string> argv;
            for (size_t k = 0; k < o.argv.size(); ++k) {
                const std::string& a = o.argv[k];
                if (a == "-o" || a == "-MF" || a == "-MT" || a == "-MQ") ++k;
                else if (a != "-MD" && a != "-MMD" && a.rfind("-fdeps-", 0) != 0) argv.push_back(a);
            }
            add(argv, {"-ftrivial-auto-var-init=zero", "-o", to.string()});
            if (c_.keeps_before_constructor_) argv.push_back(keep_before_constructor);
            const ModuleFiles kept(copy_.dir / folder_of_target(o.file));
            auto compiles = [&] { return rsob::run({argv, copy_.build_env, o.folder, {}, std::max(1.0, end_ - now())}).ok(); };
            if (compiles()) return;
            // Clang refuses precompiled headers and modules that were made without this flag
            add(argv, {"-Xclang", "-fno-validate-pch"});
            if (!compiles()) throw Stop{"a file could not be compiled for a cross-check"};
        }

        // CMakeFiles/<target>.dir, where the build also puts what it makes from the interface of a module
        static fs::path folder_of_target(const fs::path& object) {
            fs::path out;
            for (const auto& part : object) {
                out /= part;
                if (part.extension() == ".dir") break;
            }
            return out;
        }

        // Puts these files back as they were. Compiling the interface of a module writes one, and the build would
        // then compile everything again that uses the module.
        class ModuleFiles {
        public:
            explicit ModuleFiles(const fs::path& folder) {
                std::error_code ec;
                for (const auto& e : fs::directory_iterator(folder, ec))
                    if (const auto type = e.path().extension(); type == ".pcm" || type == ".gcm") files_[e.path()] = {read_file(e.path()), fs::last_write_time(e.path())};
            }
            ~ModuleFiles() {
                std::error_code ec;
                for (const auto& [file, old] : files_) {
                    if (fs::last_write_time(file, ec) == old.second && !ec) continue;
                    std::ofstream(file, std::ios::binary) << old.first;
                    fs::last_write_time(file, old.second, ec);
                }
            }
            ModuleFiles(const ModuleFiles&) = delete;
            ModuleFiles& operator=(const ModuleFiles&) = delete;

        private:
            std::map<fs::path, std::pair<std::string, fs::file_time_type>> files_;
        };

        // Puts one version of an object into the copy. `folders` gets the folders it lies in.
        void place(size_t i, From from, std::set<fs::path>& folders) {
            const fs::path to = copy_.dir / objects_[i].file;
            fs::remove(to);
            // The one of the normal build may be out of date if the build has compiled it again since. If there is
            // none, it is compiled.
            if (from == From::cure) compile_with_zeros(objects_[i], to);
            if (from != From::normal || made_again_.count(i) == 0) {
                if (from != From::cure) fs::copy_file((from == From::setting ? changed_ : normal_) / objects_[i].file, to);
                // Ninja compiles a file again if the object is newer than what it has noted about it
                fs::last_write_time(to, dates_[i]);
            }
            for (fs::path f = objects_[i].file.parent_path(); !f.empty(); f = f.parent_path()) folders.insert(f);
            made_from_[i] = from;
        }

        // Deletes the programs and libraries that contain objects from these folders, so that they are linked again.
        void forget_what_is_made_from(const std::set<fs::path>& folders) const {
            std::set<std::string> ids;
            for (const auto& [id, t] : c_.targets_)
                if (folders.count(t.objects) > 0) ids.insert(id);
            // the objects of an object library go into the targets that need it
            for (bool more = true; more;) {
                more = false;
                for (const auto& [id, t] : c_.targets_)
                    for (const auto& n : t.needs)
                        if (auto it = c_.targets_.find(n); ids.count(n) > 0 && it != c_.targets_.end() && it->second.type == "OBJECT_LIBRARY") more |= ids.insert(id).second;
            }
            const fs::path root = fs::canonical(copy_.root);
            for (const auto& id : ids) {
                const auto& t = c_.targets_.at(id);
                if (t.type == "OBJECT_LIBRARY") continue;
                for (const auto& file : t.files) {
                    // a library with a version is a link to the file with the version in its name
                    for (fs::path next = copy_.dir / file; !next.empty();) {
                        const fs::path full = fs::weakly_canonical(next.parent_path()) / next.filename();
                        if (std::mismatch(root.begin(), root.end(), full.begin(), full.end()).first != root.end()) break;
                        std::error_code ec;
                        next = fs::is_symlink(fs::symlink_status(full, ec)) ? full.parent_path() / fs::read_symlink(full, ec) : fs::path();
                        fs::remove(full);
                    }
                }
            }
        }

        std::string name_of(size_t i) const {
            const auto& o = objects_[i];
            const fs::path file = o.source, below = file.lexically_relative(copy_.source);
            const bool own = !below.empty() && *below.begin() != "..";
            std::string out = own ? below.string() : file.string();
            if (std::count_if(objects_.begin(), objects_.end(), [&](const Object& other) { return other.source == o.source; }) > 1) out += " in " + o.target;
            return out;
        }

        const Checker& c_;
        SettingId setting_;
        Tree copy_;
        fs::path normal_, changed_;  // build folders
        double end_;
        std::vector<Object> objects_;  // the ones that differ
        std::vector<fs::file_time_type> dates_;  // that they have in the copy
        Parts made_again_;  // that the build has compiled in the copy
        std::vector<From> made_from_;  // what they are in the copy now
        std::set<std::string> targets_;  // that are built for the current test, empty for all
        std::vector<std::vector<Parts>> answers_;
        std::string trouble_;
    };

    // Were the wider CPU instructions enough to break the tests, or did it take fusing?
    void blame_fusing(SettingResult& x, const Tree& fused) {
        Tree t = fused;
        place(t, "fused-math-control");
        make_room(t);
        t.cflags = base_.cflags;
        t.cxxflags = base_.cxxflags;
        add_before(t.cflags, fused_math_control_flags());
        add_before(t.cxxflags, fused_math_control_flags());
        if (!t.config_flags.empty()) t.config_flags = fused_math_control_flags();
        if (!configure(t) || !t.build()) {
            x.note = "the control build without fusing failed, so the CPU instructions of x86-64-v3 are not ruled out";
        } else {
            size_t still = 0;
            for (const auto& f : x.findings) still += is_finding(judge(normal_repeat(f.test), repeat(t, {}, f.test, limit_)));
            if (still == 0) x.note = "the same CPU flags without fusing pass, so fusing is the cause";
            else if (still == x.findings.size()) x.note = "these fail without fusing too, so the cause is -march=x86-64-v3 and not fusing";
            else x.note = std::to_string(still) + " of them fail without fusing too, because of -march=x86-64-v3";
        }
        if (!o_.keep) drop(t);
    }

    // Build trees are kept only where there is something to look at.
    void finish(const SettingResult& x, const Tree& t) {
        if (machine_control_ && !o_.keep) drop(*machine_control_);
        machine_control_.reset();
        if (o_.keep || !x.setting.rebuild || !x.findings.empty()) return;
        if (reference_ && reference_->tree.root == t.root) reference_->can_go = true;
        else drop(t);
    }

    // The C and the C++ compiler for other-compiler. Either can be empty.
    std::pair<std::string, std::string> second_compiler() const {
        std::string cxx = o_.other_cxx.empty() ? find_versioned(clang_ ? "g++" : "clang++") : find_program(o_.other_cxx);
        std::string cc = !o_.other_cc.empty() ? find_program(o_.other_cc) : cxx.empty() ? "" : c_compiler_for(cxx);
        return {cc, cxx};
    }

    // The first error about something from libc++ that is in no object file or library.
    static std::string missing_from_library(const std::string& log) {
        for (const auto& l : split_lines(log))
            if (l.find("std::__1::") != l.npos && (l.find("undefined reference to ") != l.npos || l.find("undefined symbol: ") != l.npos)) return printable(trim(l).substr(0, 300));
        return {};
    }

    // With GCC as the normal compiler, the build of other-compiler is what other-library is compared with.
    void keep_for_library(const SettingResult& x, const Tree& t, const std::optional<std::vector<TestResult>>& results, const std::set<fs::path>& made) {
        if (x.setting.id != SettingId::other_compiler || clang_ || !is_clang(t.cxx) || !wanted(SettingId::other_library)) return;
        // before a build there is nothing in `made`
        reference_ = Reference{t, results, made, commands_of(t), x.incomplete_build, false, made.empty() ? Status::not_configured : Status::checked, x.error};
    }

    // Builds the project with Clang and libstdc++, if other-compiler has not done it.
    void build_reference(const Tree& like) {
        Tree t = like;
        place(t, library_control);
        make_room(t);
        say_("other-library: first a build with Clang and libstdc++");
        reference_ = Reference{t, {}, {}, {}, false, true, Status::checked, {}};
        Reference& r = *reference_;
        if (!configure(t)) {
            r.status = Status::not_configured;
            r.error = copy_error_.empty() ? t.why("configure") : copy_error_;
            return;
        }
        r.commands = commands_of(t);
        r.incomplete = !t.build() && (!normal_incomplete_ || lacks_something(t));
        if (r.incomplete) r.error = t.why("build", normal_incomplete_ ? normal_log_for(t) : "");
        r.made = t.made();
        r.results = t.run_tests({}, limit_, o_.test_jobs);
    }

    // libc++ comes with Clang. If GCC makes the normal build, a difference to that could also come from the
    // compiler, so a build with Clang and libstdc++ takes its place here.
    SettingResult library_against_clang(const Setting& s, const Baseline& base) {
        SettingResult x;
        x.setting = s;
        x.expected = static_cast<int>(base.steady.size());
        Tree like = base_;
        if (unavailable(x, like)) return drop_reference(x);
        if (!reference_) build_reference(like);
        Reference& r = *reference_;
        if (r.status != Status::checked) {
            gave_up(x, r.status, x.note);
            x.error = "already with Clang and libstdc++, which it is compared with: " + r.error;
            return drop_reference(x);
        }
        const Setting other = *std::find_if(all_settings().begin(), all_settings().end(), [](const Setting& o) { return o.id == SettingId::other_compiler; });
        if (const Reach reach = measure_reach(other, normal_db_, r.commands, like.cc, like.cxx, ask_compiler_to_fuse); reach.applied == 0) {
            gave_up(x, Status::not_applied, "the project chooses its compiler itself");
            return drop_reference(x);
        }
        // the tests that pass in both
        const auto results = r.results.value_or(std::vector<TestResult>());
        Baseline both = split_baseline(results, results);
        std::erase_if(both.steady, [&](const TestResult& t) { return std::none_of(base.steady.begin(), base.steady.end(), [&](const TestResult& b) { return b.name == t.name; }); });
        std::erase_if(both.failing, [&](const std::string& t) { return std::find(base.failing.begin(), base.failing.end(), t) == base.failing.end(); });
        if (both.steady.empty()) {
            gave_up(x, Status::not_compared, "");
            x.error = "no test passes with Clang and libstdc++, which it is compared with" + (r.error.empty() ? "" : ". The first error: " + r.error);
            return drop_reference(x);
        }
        Reference normal;
        std::map<std::string, std::vector<TestResult>> repeats;
        double limit = limit_for(both.slowest, o_.test_timeout);
        auto exchange = [&] {
            std::swap(base_, normal.tree);
            std::swap(made_, normal.made);
            std::swap(normal_db_, normal.commands);
            std::swap(normal_incomplete_, normal.incomplete);
            std::swap(repeats_, repeats);
            std::swap(limit_, limit);
        };
        normal.tree = r.tree;
        normal.made = r.made;
        normal.commands = r.commands;
        normal.incomplete = r.incomplete || normal_incomplete_;
        exchange();
        try {
            x = one(s, both);
        } catch (...) {
            exchange();
            throw;
        }
        exchange();
        x.reference_error = r.error;
        x.not_compared = static_cast<int>(base.steady.size() - both.steady.size());
        x.expected = static_cast<int>(base.steady.size());
        return drop_reference(x);
    }

    SettingResult drop_reference(const SettingResult& x) {
        if (reference_ && reference_->can_go && !o_.keep) drop(reference_->tree);
        reference_.reset();
        return x;
    }

    // Targets whose program the test starts.
    std::set<std::string> programs_of(const Tree& t, const std::string& test) const {
        std::set<std::string> out;
        const auto words = t.words_of(test);
        for (const auto& [id, target] : targets_)
            for (const auto& file : target.files) {
                if (target.type != "EXECUTABLE") continue;
                const std::string path = (t.dir / file).lexically_normal().string();
                for (const auto& w : words) {
                    for (size_t at = 0; (at = w.find(path, at)) != w.npos; ++at)
                        if (const size_t end = at + path.size(); end == w.size() || std::string(" \"';,)").find(w[end]) != std::string::npos) out.insert(id);
                }
            }
        return out;
    }

    // True if one of the programs of the test, or of the libraries that are built for them, is as asked. If the test
    // names no program of the project, all of them are looked at.
    bool any_program(const Tree& t, const std::string& test, const std::function<bool(const fs::path&)>& is) const {
        std::set<std::string> seen;
        const auto programs = programs_of(t, test);
        std::vector<std::string> open(programs.begin(), programs.end());
        if (open.empty())
            for (const auto& [id, target] : targets_) open.push_back(id);
        while (!open.empty()) {
            const std::string id = open.back();
            open.pop_back();
            auto it = targets_.find(id);
            if (it == targets_.end() || !seen.insert(id).second) continue;
            add(open, it->second.needs);
            if (it->second.type != "EXECUTABLE" && it->second.type != "SHARED_LIBRARY" && it->second.type != "MODULE_LIBRARY") continue;
            for (const auto& file : it->second.files)
                if (is(t.dir / file)) return true;
        }
        return false;
    }

    // Loads libstdc++ next to libc++. Then a finished library was made for the other one, and the two may take each
    // other's objects for their own.
    bool loads_both(const Tree& t, const std::string& test) const {
        return any_program(t, test, [](const fs::path& file) {
            const std::string loaded = capture({"ldd", file.string()});
            return loaded.find("libstdc++.so") != loaded.npos && loaded.find("libc++.so") != loaded.npos;
        });
    }

    // Has the checks of -fsanitize=vptr, which is a part of -fsanitize=undefined. They call the C++ library, and
    // that calls the program back if it is linked without -Bsymbolic-functions, as Ubuntu does for cross compilers
    // only. This never ends.
    bool checks_types(const Tree& t, const std::string& test) const {
        return any_program(t, test, [](const fs::path& file) { return read_file(file).find("__ubsan_handle_dynamic_type_cache_miss") != std::string::npos; });
    }

    const Options& o_;
    const Progress& say_;
    fs::path work_;
    int lock_ = -1;  // on the marker, as long as the work folder is in use
    std::string cc_, cxx_, generator_;
    bool clang_ = false;
    bool normal_incomplete_ = false;
    Tree::Targets targets_;  // of the normal build
    std::set<fs::path> made_;  // what the normal build made, before its tests ran
    fs::path source_;
    std::vector<std::string> args_;  // for CMake, as the user gave them
    bool copies_ = true;  // each build gets its own copy of the source
    mutable std::string copy_error_;  // of the last build to be configured
    bool in_place_ = false;  // that did not work out, and the user's own folder is tried
    bool inside_ = false;  // and is done in a folder of that copy
    std::vector<fs::path> left_in_source_;  // programs that the project puts there
    Tree base_;
    std::vector<CompileCommand> normal_db_;
    std::map<std::string, std::vector<TestResult>> repeats_;
    std::optional<Reference> reference_;  // for other-library, if GCC makes the normal build
    std::string own_emulator_;              // for programs of this machine
    std::vector<std::string> machine_args_;  // for CMake, to build for the other machine
    bool starts_others_ = false;            // the system runs programs of the other machine when they are started
    std::optional<Tree> machine_control_;
    bool keeps_before_constructor_ = false;  // stack-pattern has a second flag, for GCC
    std::map<std::string, SettingResult> cleared_;  // settled by together()
    double limit_ = 120;
};

}  // namespace

std::string not_built_hint(size_t tests) {
    return std::to_string(tests) + (tests == 1 ? " test could not start because its program was" : " tests could not start because their programs were") + " not built. If the project has a separate target for its tests, name it with --target.";
}

size_t Report::findings() const {
    size_t n = 0;
    for (const auto& s : settings) n += s.findings.size();
    return n;
}

bool Report::complete() const {
    return error.empty() && !normal_incomplete && std::all_of(settings.begin(), settings.end(), [](const SettingResult& s) { return s.complete(); });
}

Report check(const Options& o, const Progress& say) { return Checker(o, say).run(); }

}  // namespace rsob

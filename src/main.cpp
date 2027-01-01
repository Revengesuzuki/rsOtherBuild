#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>
#include <sys/stat.h>
#include <unistd.h>

#include "check.h"
#include "process.h"
#include "report.h"
#include "text.h"

#if !defined(__linux__) || !(defined(__x86_64__) || defined(__aarch64__))
#error "rsOtherBuild has only been written and tested for Linux on x86-64 and 64-bit ARM"
#endif

namespace {

constexpr const char* usage = R"(Usage: rsotherbuild [options] <project folder> [-- <cmake arguments>]

Builds a CMake project under other legal compiler choices, runs its CTest suite
in every build and lists the tests that pass normally and fail only there.

  --only NAME          check this setting only (repeat for more)
  --skip NAME          leave this setting out (repeat for more)
  --list               show the settings and stop
  --target NAME        build this target too, for projects that keep their tests out
                       of a plain build (repeat for more)
  --work DIR           where to build (default: ./rsotherbuild-work)
  --keep               keep every build folder, not just those with a finding
  -j, --jobs N         build jobs (default: number of CPUs)
  --test-jobs N        tests at the same time (default: 1)
  --test-timeout SEC   limit for a test that sets none of its own (default: 120)
  --build-timeout SEC  limit for each configure and build step (default: none)
  --repeat N           times to repeat a test that differs (default: 3)
  --max-repeat N       tests to repeat per setting (default: 20)
  --search-time SEC    limit for finding the source files behind the findings of one
                       setting (default: 600, 0 for no search)
  --cxx, --cc PATH     compilers of the normal build
  --other-cxx, --other-cc PATH
                       compilers for other-compiler, and for other-library
                       if the normal build is not done with Clang
  --json FILE          write the full result as JSON
  --markdown FILE      write a summary, or add it to the job summary of GitHub or to
                       an earlier summary
  --fast               try the settings that only add flags in one build first,
                       and one by one if a test differs there
  --ccache             compile through ccache
  --drop-objects       delete object files after each build, to save disk space
  --strict             exit with 3 if there is no finding but something was not checked
  --version, --help

Exit code: 0 no finding, 1 at least one finding, 2 the check could not run.
)";

int number(const std::string& option, const std::string& v, int least) {
    char* end = nullptr;
    long n = std::strtol(v.c_str(), &end, 10);
    if (v.empty() || *end || n < least || n > 1000000) throw std::runtime_error(option + " needs a whole number, at least " + std::to_string(least) + ".");
    return static_cast<int>(n);
}

// True for a report that --json has written. Version 3.0.0 and earlier had no line with the name of the tool,
// and "version" and "source" alone are also how a package.json can begin.
bool is_report(const std::string& text) {
    size_t at = 0;
    auto skip = [&](const std::string& s) {
        if (text.compare(at, s.size(), s) != 0) return false;
        at += s.size();
        return true;
    };
    if (!skip("{\n")) return false;
    if (skip("  \"tool\": \"rsOtherBuild\",\n")) return true;
    if (!skip("  \"version\": \"")) return false;
    at = text.find('\n', at);
    if (at == text.npos || !skip("\n  \"source\": \"")) return false;
    at = text.find('\n', at);
    return at != text.npos && (skip("\n  \"complete\": true,\n  \"findings\": ") || skip("\n  \"complete\": false,\n  \"findings\": ")) && text.find("\n  \"source_copied\": ", at) != text.npos;
}

// Opens the file for --json, or says why it is left alone. Only a report, an empty file or a device like /dev/null is
// written over. A link is not followed, unless it leads to a pipe or a device, as /dev/stdout does.
int open_report(const std::string& path, bool create) {
    const std::string other = " Name another file with --json.";
    struct stat info = {};
    const bool there = stat(path.c_str(), &info) == 0;
    if (there && S_ISDIR(info.st_mode)) throw std::runtime_error(path + " is a folder." + other);
    if (there && (S_ISCHR(info.st_mode) || S_ISFIFO(info.st_mode))) return create ? open(path.c_str(), O_WRONLY | O_CLOEXEC) : -1;
    struct stat itself = {};
    if (lstat(path.c_str(), &itself) != 0) {
        // O_EXCL, in case something has just been put there
        return create ? open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666) : -1;
    }
    if (S_ISLNK(itself.st_mode)) throw std::runtime_error(path + " is a link, and the report does not go through links." + other);
    if (!S_ISREG(itself.st_mode)) throw std::runtime_error(path + " is not an ordinary file." + other);
    const int fd = open(path.c_str(), (create ? O_RDWR : O_RDONLY) | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) throw std::runtime_error("Could not open " + path + "." + other);
    std::string start(65536, '\0');
    const ssize_t n = pread(fd, start.data(), start.size(), 0);
    start.resize(n > 0 ? static_cast<size_t>(n) : 0);
    if (n < 0 || (n > 0 && !is_report(start))) {
        close(fd);
        throw std::runtime_error(path + " exists and is not a report of rsotherbuild, so it is left as it is." + other);
    }
    if (create && ftruncate(fd, 0) == 0) return fd;
    close(fd);
    return -1;
}

void write_all(int fd, const std::string& path, const std::string& text) {
    size_t done = 0;
    while (fd >= 0 && done < text.size()) {
        const ssize_t n = write(fd, text.data() + done, text.size() - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        done += static_cast<size_t>(n);
    }
    if (fd < 0 || close(fd) != 0 || done < text.size()) throw std::runtime_error("Could not write " + path);
}

// Opens the file for --markdown, or says why it is left alone. Text is only added to the job summary of GitHub, to a
// file that begins with a summary of ours, and to an empty one.
int open_summary(const std::string& path, bool create) {
    const std::string other = " Name another file with --markdown.";
    const int flags = O_WRONLY | O_APPEND | O_CLOEXEC;
    struct stat info = {}, job = {}, itself = {};
    const bool there = stat(path.c_str(), &info) == 0;
    if (there && S_ISDIR(info.st_mode)) throw std::runtime_error(path + " is a folder." + other);
    if (there && (S_ISCHR(info.st_mode) || S_ISFIFO(info.st_mode))) return create ? open(path.c_str(), flags) : -1;
    const char* summary = std::getenv("GITHUB_STEP_SUMMARY");
    if (there && S_ISREG(info.st_mode) && summary && stat(summary, &job) == 0 && job.st_dev == info.st_dev && job.st_ino == info.st_ino) return create ? open(path.c_str(), flags) : -1;
    if (lstat(path.c_str(), &itself) != 0) return create ? open(path.c_str(), flags | O_CREAT | O_EXCL, 0666) : -1;
    if (S_ISLNK(itself.st_mode)) throw std::runtime_error(path + " is a link, and the summary does not go through links." + other);
    if (!S_ISREG(itself.st_mode)) throw std::runtime_error(path + " is not an ordinary file." + other);
    const int fd = open(path.c_str(), (create ? O_RDWR | O_APPEND : O_RDONLY) | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) throw std::runtime_error("Could not open " + path + "." + other);
    const std::string heading = rsob::markdown_heading;
    std::string start(heading.size(), '\0');
    const ssize_t n = pread(fd, start.data(), start.size(), 0);
    if (n < 0 || (n > 0 && start != heading)) {
        close(fd);
        throw std::runtime_error(path + " exists and does not begin with a summary of rsotherbuild, so it is left as it is." + other);
    }
    if (create) return fd;
    close(fd);
    return -1;
}

// Before hours of work: can this file be made? The work folder is made by the run.
void check_folder_of(const std::string& path, const std::filesystem::path& work) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path file = fs::absolute(path).lexically_normal(), folder = file.parent_path(), below = file.lexically_relative(fs::absolute(work).lexically_normal());
    if (fs::exists(fs::symlink_status(file, ec)) || (!below.empty() && *below.begin() != "..")) return;
    if (!fs::is_directory(folder, ec)) throw std::runtime_error("There is no folder " + folder.string() + " to write " + file.filename().string() + " to.");
    if (access(folder.c_str(), W_OK | X_OK) != 0) throw std::runtime_error("Could not write to the folder " + folder.string());
}

void check_cmake() {
    if (rsob::TempFile().path().empty()) throw std::runtime_error("Could not make a temporary file in /tmp.");
    std::string v = rsob::capture({"cmake", "--version"});
    int major = 0, minor = 0;
    if (std::sscanf(v.c_str(), "cmake version %d.%d", &major, &minor) != 2) throw std::runtime_error("cmake was not found.");
    if (major < 3 || (major == 3 && minor < 21)) throw std::runtime_error("CMake 3.21 or newer is needed for ctest --output-junit.");
    if (rsob::find_program("ctest").empty()) throw std::runtime_error("ctest was not found.");
}

int run(int argc, char** argv) {
    rsob::Options o;
    std::string json, markdown;
    bool strict = false;
    std::vector<std::string> args(argv + 1, argv + argc);
    for (size_t i = 0; i < args.size(); ++i) {
        std::string a = args[i];
        if (a == "--") {
            o.cmake_args.assign(args.begin() + static_cast<long>(i) + 1, args.end());
            break;
        }
        std::string inline_value;
        bool has_inline = false;
        if (size_t eq = a.find('='); a.rfind("--", 0) == 0 && eq != a.npos) {
            inline_value = a.substr(eq + 1);
            a.resize(eq);
            has_inline = true;
        }
        if (a.size() > 2 && a.rfind("-j", 0) == 0) {  // -j4
            inline_value = a.substr(2);
            a = "-j";
            has_inline = true;
        }
        static const std::set<std::string> alone = {"--help", "--version", "--list", "--keep", "--fast", "--ccache", "--drop-objects", "--strict"};
        if (has_inline && alone.count(a) > 0) throw std::runtime_error(a + " takes no value.");
        auto given = [&]() -> std::string {
            if (has_inline) return inline_value;
            if (i + 1 >= args.size() || args[i + 1] == "--") throw std::runtime_error(a + " needs a value.");
            return args[++i];
        };
        auto value = [&] {
            const std::string v = given();
            if (v.empty()) throw std::runtime_error(a + " needs a value.");
            return v;
        };
        auto setting = [&] {
            std::string v = value();
            const rsob::Setting* s = rsob::find_setting(v);
            if (!s) throw std::runtime_error("Unknown setting: " + v + ". See --list.");
            return s->name;
        };
        if (a == "--help" || a == "-h") { std::cout << usage; return 0; }
        else if (a == "--version") { std::cout << "rsotherbuild " << RSOB_VERSION << "\nCopyright (C) 2026 Revengesuzuki\nhttps://github.com/Revengesuzuki/rsOtherBuild\nLicense GPL-3.0-or-later, with the additional terms in NOTICE. No warranty.\n"; return 0; }
        else if (a == "--list") {
            for (const auto& s : rsob::all_settings()) std::cout << s.name << std::string(16 - s.name.size(), ' ') << s.about << "\n";
            return 0;
        }
        else if (a == "--only") o.only.push_back(setting());
        else if (a == "--skip") o.skip.push_back(setting());
        else if (a == "--target") o.targets.push_back(value());
        else if (a == "--work") o.work = value();
        else if (a == "--keep") o.keep = true;
        else if (a == "--fast") o.fast = true;
        else if (a == "--ccache") o.ccache = true;
        else if (a == "--jobs" || a == "-j") o.jobs = number(a, value(), 1);
        else if (a == "--test-jobs") o.test_jobs = number(a, value(), 1);
        else if (a == "--test-timeout") o.test_timeout = number(a, value(), 1);
        else if (a == "--build-timeout") o.build_timeout = number(a, value(), 1);
        else if (a == "--repeat") o.repeat = number(a, value(), 1);
        else if (a == "--max-repeat") o.max_repeat_tests = number(a, value(), 1);
        else if (a == "--search-time") o.search_time = number(a, value(), 0);
        else if (a == "--cxx") o.cxx = value();
        else if (a == "--cc") o.cc = value();
        else if (a == "--other-cxx") o.other_cxx = value();
        else if (a == "--other-cc") o.other_cc = value();
        else if (a == "--json") json = value();
        else if (a == "--markdown") markdown = value();
        else if (a == "--drop-objects") o.drop_objects = true;
        else if (a == "--strict") strict = true;
        else if (a.size() > 1 && a[0] == '-') throw std::runtime_error("Unknown option: " + a);
        else if (!o.source.empty()) throw std::runtime_error("Only one project folder can be checked at a time.");
        else o.source = args[i];
    }
    if (o.source.empty()) throw std::runtime_error("Name the project folder to check. See --help.");
    if (!std::filesystem::is_regular_file(o.source / "CMakeLists.txt")) throw std::runtime_error("There is no CMakeLists.txt in " + o.source.string());
    if (std::none_of(rsob::all_settings().begin(), rsob::all_settings().end(), [&](const rsob::Setting& s) { return (o.only.empty() || std::count(o.only.begin(), o.only.end(), s.name) > 0) && std::count(o.skip.begin(), o.skip.end(), s.name) == 0; }))
        throw std::runtime_error("--only and --skip leave no setting to check.");
    // now, and not after an hour
    if (!json.empty()) {
        open_report(json, false);
        check_folder_of(json, o.work);
    }
    if (!markdown.empty()) {
        open_summary(markdown, false);
        check_folder_of(markdown, o.work);
    }
    if (!json.empty() && !markdown.empty() && std::filesystem::weakly_canonical(json) == std::filesystem::weakly_canonical(markdown) && !std::filesystem::is_character_file(json)) throw std::runtime_error("--json and --markdown need two different files.");
    check_cmake();

    rsob::Report r = rsob::check(o, [](const std::string& step) { std::cerr << "rsotherbuild: " << step << std::endl; });
    std::cout << rsob::text_report(r);
    if (!json.empty()) write_all(open_report(json, true), json, rsob::json_report(r));
    if (!markdown.empty()) write_all(open_summary(markdown, true), markdown, rsob::markdown_report(r));
    if (!r.error.empty()) return 2;
    if (r.findings() > 0) return 1;
    return strict && !r.complete() ? 3 : 0;
}

}  // namespace

int main(int argc, char** argv) {
    // Where one of these is closed, the next file that is opened would take its place and get our text.
    for (int fd = open("/dev/null", O_RDWR); fd >= 0; fd = open("/dev/null", O_RDWR))
        if (fd > 2) { close(fd); break; }
    // These are for the make that has started us, and may tell it to build nothing or to ignore errors.
    for (const char* name : {"MAKEFLAGS", "MFLAGS", "GNUMAKEFLAGS", "MAKELEVEL"}) unsetenv(name);
    rsob::install_signal_handlers();
    rsob::drop_relative_path_entries();
    try {
        return run(argc, argv);
    } catch (const std::exception& e) {
        std::cerr << "rsotherbuild: " << e.what() << "\n";
        return 2;
    }
}

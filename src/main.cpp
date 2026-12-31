#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <stdexcept>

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
  --markdown FILE      add a summary to this file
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

void check_cmake() {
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
        auto value = [&]() -> std::string {
            if (has_inline) return inline_value;
            if (i + 1 >= args.size() || args[i + 1] == "--") throw std::runtime_error(a + " needs a value.");
            return args[++i];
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
        else if (a == "--work") {
            o.work = value();
            if (o.work.empty()) throw std::runtime_error("--work needs a folder.");
        }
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
    check_cmake();

    rsob::Report r = rsob::check(o, [](const std::string& step) { std::cerr << "rsotherbuild: " << step << std::endl; });
    std::cout << rsob::text_report(r);
    auto save = [](const std::string& path, const std::string& text, std::ios::openmode mode) {
        std::ofstream f(path, mode);
        f << text;
        f.close();
        if (!f) throw std::runtime_error("Could not write " + path);
    };
    if (!json.empty()) save(json, rsob::json_report(r), std::ios::trunc);
    if (!markdown.empty()) save(markdown, rsob::markdown_report(r), std::ios::app);
    if (!r.error.empty()) return 2;
    if (r.findings() > 0) return 1;
    return strict && !r.complete() ? 3 : 0;
}

}  // namespace

int main(int argc, char** argv) {
    rsob::install_signal_handlers();
    rsob::drop_relative_path_entries();
    try {
        return run(argc, argv);
    } catch (const std::exception& e) {
        std::cerr << "rsotherbuild: " << e.what() << "\n";
        return 2;
    }
}

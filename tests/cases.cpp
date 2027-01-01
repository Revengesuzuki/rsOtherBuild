// Runs the finished program on the small projects in tests/project and reads its JSON.
#include <signal.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <stdexcept>
#include <thread>

#include "expect.h"
#include "json.h"
#include "process.h"
#include "report.h"
#include "settings.h"
#include "text.h"

namespace fs = std::filesystem;
using rsob::Json;

static std::string g_program, g_project;  // g_project may point to a copy
static fs::path g_dir;

struct Got {
    int code = 0;
    Json json;
    std::string text;

    const Json& setting(const std::string& name) const {
        for (const Json& s : json["settings"].array)
            if (s["name"].string == name) return s;
        throw std::runtime_error("no setting " + name + " in the result:\n" + text);
    }
    std::string status(const std::string& name) const { return setting(name)["status"].string; }
    // "test:kind" for each finding
    std::string found(const std::string& name, const char* list = "findings") const {
        std::vector<std::string> v;
        for (const Json& f : setting(name)[list].array) v.push_back(f["test"].string + ":" + f["kind"].string);
        return rsob::join(v, " ");
    }
};

static Got check(const std::string& which, std::vector<std::string> options = {}, std::vector<std::string> cmake = {}) {
    Got g;
    fs::path json = g_dir / "result.json", log = g_dir / "output.txt";
    fs::remove(json);
    fs::remove(log);
    std::vector<std::string> argv = {g_program, g_project, "--work", (g_dir / "work").string(), "--json", json.string()};
    argv.insert(argv.end(), options.begin(), options.end());
    argv.insert(argv.end(), {"--", "-DCASE=" + which});
    argv.insert(argv.end(), cmake.begin(), cmake.end());
    g.code = rsob::run({argv, {{"CXX", "g++"}, {"CC", "gcc"}, {"CXXFLAGS", ""}, {"CFLAGS", ""}, {"LDFLAGS", ""}, {"GLIBC_TUNABLES", ""}}, {}, log, 0}).code;
    g.text = rsob::read_file(log);
    if (fs::exists(json)) g.json = Json::parse(rsob::read_file(json));
    return g;
}

static const bool arm = rsob::this_arch == rsob::Arch::aarch64;
static const std::string other_char = arm ? "signed-char" : "unsigned-char", other_math = arm ? "split-math" : "fused-math";
static const std::vector<std::string> only_char = {"--only", other_char};

static const std::map<std::string, std::function<void()>> cases = {
    {"planted", [] {
        Got g = check("planted");
        EXPECT_EQ(g.code, 1);
        EXPECT_EQ(g.found("dirty-heap"), "heap:fails");
        EXPECT_EQ(g.found(other_char), "sign:fails");
        EXPECT_EQ(g.found("stack-pattern"), "stack:fails");
        EXPECT_EQ(g.found(other_math), "fused:fails");
        if (!arm) EXPECT(g.setting(other_math)["note"].string.find("fusing is the cause") != std::string::npos);
        // Clang also sets this global up at compile time, so it may or may not differ
        EXPECT(g.found("other-compiler").find("order:fails") != std::string::npos);
        EXPECT_EQ(g.found("reverse-init"), "globals:fails");
        EXPECT_EQ(g.found("no-asserts"), "work_in_assert:fails");
        EXPECT(g.text.find("GLIBC_TUNABLES=glibc.malloc.perturb=165 ctest") != std::string::npos);
        // what the report tells the reader to run has to exist
        for (const std::string& kept : {std::string("normal"), other_char, std::string("reverse-init")}) EXPECT(fs::exists(g_dir / "work" / kept / "build/CTestTestfile.cmake"));
    }},
    {"behind", [] {
        // for each finding, the files that are named, "+" between those that are needed together
        auto named = [](const Got& g, const std::string& setting) {
            std::map<std::string, std::string> out;
            for (const Json& f : g.setting(setting)["findings"].array) {
                std::vector<std::string> all;
                for (const Json& group : f["source_files"].array) {
                    std::vector<std::string> files;
                    for (const Json& file : group.array) files.push_back(fs::path(file.string).filename().string());
                    all.push_back(rsob::join(files, "+"));
                }
                std::sort(all.begin(), all.end());
                out[f["test"].string] = rsob::join(all, " ");
                EXPECT_EQ(all.empty(), !f["source_files_note"].string.empty());
            }
            return out;
        };
        for (const char* generator : {"Ninja", "Unix Makefiles"}) {
            if (rsob::find_program(std::string(generator) == "Ninja" ? "ninja" : "make").empty()) continue;
            Got g = check("behind", only_char, {"-G", generator});
            auto got = named(g, other_char);
            EXPECT_EQ(got.size(), 7u);
            EXPECT_EQ(got["one"], "one.cpp");
            EXPECT_EQ(got["both"], "first_half.cpp+second_half.cpp");
            EXPECT_EQ(got["each"], "either.cpp or_this.cpp");
            EXPECT_EQ(got["at_odds"], "one.cpp+either.cpp");
            // not the program that starts it, nor the file that a program has written
            EXPECT_EQ(got["started"], "helper.cpp");
            EXPECT_EQ(got["written"], "writer.cpp");
            // this one reads the flags from a file
            EXPECT_EQ(got["no_file"], "");
            EXPECT(g.text.find("source file behind it: behind/one.cpp, or a header") != std::string::npos);
            // the two builds are back in their place, and the command that repeats a test works
            for (const std::string& name : {std::string("normal"), other_char}) EXPECT(fs::is_directory(fs::symlink_status(g_dir / "work" / name)));
            for (const char* name : {"normal-set-aside", "changed-set-aside"}) EXPECT(!fs::exists(g_dir / "work" / name));
            EXPECT(rsob::run({{"ctest", "--test-dir", (g_dir / "work/normal/build").string()}, {}, {}, {}, 0}).ok());
            EXPECT(!rsob::run({{"ctest", "--test-dir", (g_dir / "work" / other_char / "build").string(), "-R", "^one$"}, {}, {}, {}, 0}).ok());
        }
        EXPECT_EQ(named(check("left_on_the_stack", {"--only", "stack-pattern"}), "stack-pattern")["left"], "reads.cpp");
        Got g = check("planted", {"--skip", "dirty-heap"});
        EXPECT_EQ(named(g, other_char)["sign"], "sign.cpp");
        EXPECT_EQ(named(g, "stack-pattern")["stack"], "stack.cpp");
        EXPECT_EQ(named(g, other_math)["fused"], "fused.cpp");
        EXPECT_EQ(named(g, "other-compiler")["order"], "order.cpp");
        EXPECT_EQ(named(g, "no-asserts")["work_in_assert"], "work_in_assert.cpp");
    }},
    {"other_library", [] {
        const std::string name = "other-library";
        for (const std::vector<std::string>& options : {std::vector<std::string>{}, {"--only", name}, {"--only", name, "--cxx", "clang++"}, {"--only", name, "--drop-objects"}, {"--only", name, "--only", "other-compiler", "--fast"}}) {
            const bool clang = options.size() == 4;
            Got g = check("library", options);
            EXPECT_EQ(g.found(name), "order:fails");
            // the other compiler alone does not change the order, and a test that fails for the compiler is not taken for one that fails for the library
            if (options.empty() || options.back() == "--fast") EXPECT_EQ(g.found("other-compiler"), "only_gcc:fails");
            const Json& s = g.setting(name);
            EXPECT_EQ(s["tests_not_compared"].number, clang ? 0.0 : 1.0);
            EXPECT_EQ(s["tests_run"].number, 2.0);
            // the C file is not counted
            EXPECT_EQ(s["files"].number, 2.0);
            EXPECT_EQ(s["files_applied"].number, 2.0);
            EXPECT(s["note"].string.find("compared with a build by the same compiler with libstdc++") != std::string::npos);
            EXPECT(s["findings"].array.at(0)["source_files_note"].string.find("two standard libraries") != std::string::npos);
            EXPECT(g.text.find("with libstdc++: passed 3 of 3") != std::string::npos);
            // what the report tells the reader to run has to exist, and what nobody needs is gone
            EXPECT(fs::exists(g_dir / "work/other-library/build/CTestTestfile.cmake"));
            EXPECT(!fs::exists(g_dir / "work/other-library-control"));
        }
        EXPECT(fs::exists(g_dir / "work/other-compiler"));
        EXPECT_EQ(check("clean", {"--only", name, "--only", "other-compiler"}).status(name), "no difference");
        EXPECT(!fs::exists(g_dir / "work/other-compiler"));
    }},
    {"other_library_not_applied", [] {
        const std::string name = "other-library";
        Got g = check("library_pinned", {"--only", name});
        EXPECT_EQ(g.status(name), "not applied");
        EXPECT(g.setting(name)["note"].string.find("-stdlib=libstdc++") != std::string::npos);
        g = check("library_only_c", {"--only", name});
        EXPECT_EQ(g.status(name), "not applied");
        EXPECT(g.setting(name)["note"].string.find("no C++ files") != std::string::npos);
        g = check("library", {"--only", name, "--cxx", "clang++"}, {"-DCMAKE_CXX_FLAGS=-stdlib=libc++", "-DCMAKE_BUILD_TYPE=Debug"});
        EXPECT_EQ(g.status(name), "same as normal");
        EXPECT_EQ(check("own_compiler", {"--only", name}).status(name), "not applied");
        g = check("needs_gcc_everywhere", {"--only", name});
        EXPECT_EQ(g.status(name), "not compared");
        EXPECT(g.setting(name)["error"].string.find("written for GCC") != std::string::npos);
        g = check("needs_gcc", {"--only", name});
        EXPECT_EQ(g.status(name), "partly checked");
        EXPECT_EQ(g.setting(name)["tests_not_compared"].number, 1.0);
        EXPECT(g.text.find("did not build there: ") != std::string::npos);
        EXPECT(g.setting(name)["reference_error"].string.find("written for GCC") != std::string::npos);
        // the project overwrites CMAKE_CXX_FLAGS
        EXPECT_EQ(check("library", {"--only", name, "--cxx", "clang++"}, {"-DOVERWRITES_FLAGS=ON"}).found(name), "order:fails");
    }},
    {"finished_library_for_the_other", [] {
        // a library that was made for libstdc++, once with its strings in the open and once hidden in a struct
        const std::string name = "other-library";
        Got g = check("library_finished", {"--only", name});
        EXPECT_EQ(g.found(name), "order:fails");
        EXPECT_EQ(g.found(name, "not_counted"), "hidden:linked to both libraries started:linked to both libraries");
        EXPECT(g.setting(name)["error"].string.find("finished library that was built with libstdc++") != std::string::npos);
        EXPECT_EQ(g.setting(name)["tests_run"].number, 4.0);
        EXPECT(!g.json["complete"].boolean);
    }},
    {"modules", [] {
        // the interface of a module is made along with its object file, and the other files are compiled against it
        const std::string cxx = std::string(rsob::find_program("g++-14").empty() ? "clang++" : "g++-14");
        for (const std::string& compiler : {std::string("clang++"), cxx}) {
            Got g = check("modules", {"--only", "stack-pattern", "--cxx", compiler}, {"-G", "Ninja"});
            if (g.code == 2 && g.text.find("does not configure") != std::string::npos) {
                std::cout << compiler << " and CMake can't build modules here\n";
                continue;
            }
            EXPECT_EQ(g.found("stack-pattern"), "left:fails");
            const Json& f = g.setting("stack-pattern")["findings"].array.at(0);
            EXPECT_EQ(f["source_files_note"].string, "");
            EXPECT_EQ(f["source_files"].array.size(), 1u);
            if (!f["source_files"].array.empty()) EXPECT_EQ(f["source_files"].array[0].array.at(0).string, "modules/reads.cppm");
        }
    }},
    {"behind_precompiled", [] {
        // Clang refuses a precompiled header that was made with other flags
        for (const char* compiler : {"g++", "clang++"}) {
            if (rsob::find_program(compiler).empty()) continue;
            Got g = check("left_on_the_stack_precompiled", {"--only", "stack-pattern", "--cxx", compiler});
            const Json& f = g.setting("stack-pattern")["findings"].array.at(0);
            EXPECT_EQ(f["source_files_note"].string, "");
            EXPECT_EQ(f["source_files"].array.size(), 1u);
            if (!f["source_files"].array.empty()) EXPECT_EQ(f["source_files"].array[0].array.at(0).string, "behind/reads.cpp");
        }
    }},
    {"behind_not_searched", [] {
        auto note = [](const Got& g) { return g.setting(other_char)["findings"].array.at(0)["source_files_note"].string; };
        EXPECT(note(check("pinned_half", {"--only", other_char, "--drop-objects"})).find("--drop-objects") != std::string::npos);
        Got g = check("pinned_half", {"--only", other_char, "--search-time", "0"});
        EXPECT_EQ(note(g), "");
        EXPECT(g.text.find("behind it") == std::string::npos);
        // what is left when a run is stopped in the middle of the search does not get in the way of the next one
        const fs::path work = g_dir / "work";
        fs::rename(work / other_char, work / "changed-set-aside");
        fs::create_directory(work / "normal-set-aside");
        fs::create_directory_symlink("normal", work / other_char);
        EXPECT_EQ(check("pinned_half", only_char).found(other_char), "sign:fails");
        EXPECT(!fs::exists(work / "changed-set-aside"));
        EXPECT(!fs::exists(work / "normal-set-aside"));
        // but a link that leads elsewhere is not ours
        fs::remove_all(work / other_char);
        fs::create_directory_symlink(g_dir, work / other_char);
        EXPECT_EQ(check("pinned_half", only_char).code, 2);
        fs::remove(work / other_char);
        // a test that hangs takes long to repeat
        g = check("hang", {"--only", other_char, "--test-timeout", "3", "--search-time", "2"});
        EXPECT_EQ(g.found(other_char), "eof:hangs");
        EXPECT(note(g).find("--search-time") != std::string::npos);
        EXPECT_EQ(check("hang", {"--only", other_char, "--test-timeout", "3"}).setting(other_char)["findings"].array.at(0)["source_files"].array.size(), 1u);
    }},
    {"other_machine", [] {
        const std::string name = "other-machine";
        for (const std::vector<std::string>& options : {std::vector<std::string>{"--only", name, "--only", other_char}, {"--only", name}, {"--only", name, "--cxx", "clang++"}, {"--only", name, "--drop-objects", "--ccache"}, {"--fast", "--only", name, "--only", "stack-pattern", "--only", other_char}}) {
            if (options.back() == "--ccache" && rsob::find_program("ccache").empty()) continue;
            Got g = check("machine", options);
            EXPECT_EQ(g.found(name), "converts:fails sign:fails");
            const Json& s = g.setting(name);
            EXPECT_EQ(s["tests_run"].number, 3.0);
            EXPECT_EQ(s["files_applied"].number, 3.0);
            const Json& converts = s["findings"].array.at(0);
            const Json& sign = s["findings"].array.at(1);
            EXPECT_EQ(converts["emulator_passed"].number, 3.0);
            EXPECT(converts["source_files_note"].string.find("two kinds of machine") != std::string::npos);
            // what the other settings say about the same test
            EXPECT_EQ(converts["also_with"].array.size(), 0u);
            const bool both = options.size() != 2 && options.back() == other_char;
            EXPECT_EQ(sign["also_with"].array.size(), both ? 1u : 0u);
            if (both) EXPECT(g.text.find("it fails with " + other_char + " too") != std::string::npos);
            EXPECT(g.text.find("under QEMU on this kind of machine: passed 3 of 3") != std::string::npos);
            EXPECT(g.text.find(" is ") == std::string::npos || g.text.find("not counted") == std::string::npos);
            // the command in the report works
            std::vector<std::string> command;
            for (const Json& word : converts["command"].array) command.push_back(word.string);
            EXPECT(!rsob::run({command, {}, {}, g_dir / "again.txt", 60}).ok());
            EXPECT(rsob::read_file(g_dir / "again.txt").find("0% tests passed, 1 tests failed out of 1") != std::string::npos);
            command.at(static_cast<size_t>(std::find(command.begin(), command.end(), "-R") - command.begin()) + 1) = "^ok$";
            EXPECT(rsob::run({command, {}, {}, {}, 60}).ok());
            EXPECT(!fs::exists(g_dir / "work/other-machine-control"));
        }
        EXPECT_EQ(check("clean", {"--only", name}, {"-G", "Unix Makefiles"}).status(name), "no difference");
        EXPECT(!fs::exists(g_dir / "work/other-machine"));
    }},
    {"other_machine_hang", [] {
        EXPECT_EQ(check("machine_waits", {"--only", "other-machine", "--test-timeout", "1"}).found("other-machine"), "converts:fails sign:fails waits:hangs");
    }},
    {"other_machine_emulator", [] {
        // what fails in the emulator for this kind of machine as well is not the machine's fault
        Got g = check("machine_emulator", {"--only", "other-machine"});
        EXPECT_EQ(g.found("other-machine"), "converts:fails sign:fails");
        // The C++ library that comes with a cross compiler may be linked in another way than the one of a real machine. Then this test
        // fails, and otherwise it passes.
        std::string left_out = g.found("other-machine", "not_counted");
        if (const std::string its = "polymorphic:built with a sanitizer "; left_out.find(its) != std::string::npos) left_out.erase(left_out.find(its), its.size());
        EXPECT_EQ(left_out, "by_hand:beyond the emulator by_hand_in_a_script:beyond the emulator cross:beyond the emulator sorted:beyond the emulator traced:beyond the emulator traced_by_shell:beyond the emulator");
        EXPECT(!g.json["complete"].boolean);
    }},
    {"other_machine_starts", [] {
        // Whether a program for the other machine can start another one depends on the system
        Got g = check("machine_starts", {"--only", "other-machine"});
        EXPECT_EQ(g.found("other-machine"), "converts:fails sign:fails");
        if (rsob::read_file("/proc/sys/fs/binfmt_misc/" + std::string(arm ? "qemu-x86_64" : "qemu-aarch64")).empty()) {
            EXPECT_EQ(g.found("other-machine", "not_counted"), "starts_traced:beyond the emulator by_shell:not emulated starts:not emulated starts_quietly:not emulated");
            EXPECT(g.text.find("binfmt_misc") != std::string::npos);
        } else {
            EXPECT_EQ(g.found("other-machine", "not_counted"), "starts_traced:beyond the emulator");
        }
    }},
    {"other_machine_parts", [] {
        Got g = check("machine_parts", {"--only", "other-machine"});
        EXPECT_EQ(g.found("other-machine"), "converts:fails sign:fails");
        EXPECT(g.setting("other-machine")["error"].string != "");
        EXPECT_EQ(g.found("other-machine", "not_counted"), "native_only:missing parts starts_native:missing parts uses_finished:missing parts");
        EXPECT(!g.json["complete"].boolean);
        // tests that the project leaves out when it is built for another machine
        g = check("machine_untested", {"--only", "other-machine"});
        EXPECT_EQ(g.found("other-machine"), "");
        EXPECT(g.text.find("2 of 3 did not run") != std::string::npos);
        g = check("machine_pinned", {"--only", "other-machine"});
        EXPECT_EQ(g.status("other-machine"), "not applied");
    }},
    {"other_machine_missing", [] {
        // a PATH without the cross compiler, and one without QEMU
        const fs::path bin = g_dir / "bin";
        const std::string path = std::getenv("PATH");
        for (const char* gone : {"-linux-gnu-", "qemu-"}) {
            fs::remove_all(bin);
            fs::create_directories(bin);
            for (const char* folder : {"/usr/local/bin", "/usr/bin", "/bin"}) {
                std::error_code ec;
                for (const auto& e : fs::directory_iterator(folder, ec))
                    if (e.path().filename().string().find(gone) == std::string::npos) fs::create_symlink(e.path(), bin / e.path().filename(), ec);
            }
            setenv("PATH", bin.c_str(), 1);
            Got g = check("clean", {"--only", "other-machine"});
            setenv("PATH", path.c_str(), 1);
            EXPECT_EQ(g.code, 0);
            EXPECT_EQ(g.status("other-machine"), "not available");
            EXPECT(g.setting("other-machine")["note"].string.find("On Ubuntu") != std::string::npos);
        }
    }},
    {"unset_member", [] {
        for (const char* compiler : {"g++", "clang++"}) {
            for (const char* which : {"unset_member", "unset_member_own_flags"}) {
                Got g = check(which, {"--only", "stack-pattern", "--cxx", compiler});
                EXPECT_EQ(g.found("stack-pattern"), "unset_member:fails");
                EXPECT(g.text.find("source file behind it: unset_member.cpp") != std::string::npos);
                EXPECT_EQ(g.text.find("-flifetime-dse=1") != std::string::npos, std::string(compiler) == "g++");
            }
            // the flag for GCC would stop a build that the project does with Clang in any case
            EXPECT_EQ(check("unset_member_own_compiler", {"--only", "stack-pattern", "--cxx", compiler}).found("stack-pattern"), "unset_member:fails");
            // built together with another setting first
            EXPECT_EQ(check("unset_member", {"--fast", "--only", "stack-pattern", "--only", other_char, "--cxx", compiler}).found("stack-pattern"), "unset_member:fails");
        }
    }},
    {"json_file", [] {
        // --json only writes over a report of its own
        const fs::path file = g_dir / "result.json", precious = g_dir / "precious.cpp", link = g_dir / "link.json", work = g_dir / "json-work";
        auto start = [&](const fs::path& to) {
            return rsob::run({{g_program, g_project, "--work", work.string(), "--only", other_char, "--json", to.string(), "--", "-DCASE=clean"}, {{"CXX", "g++"}, {"CC", "gcc"}}, {}, g_dir / "output.txt", 0}).code;
        };
        auto write = [](const fs::path& to, const std::string& text) { std::ofstream(to, std::ios::trunc) << text; };
        for (const auto& p : {file, precious, link, work}) fs::remove_all(p);
        const std::string source = "int main() {}\n", package = "{\n  \"version\": \"1.0.0\",\n  \"source\": \"src/index.js\"\n}\n";
        for (const std::string& text : {source, package}) {
            write(precious, text);
            EXPECT_EQ(start(precious), 2);
            EXPECT_EQ(rsob::read_file(precious), text);
            EXPECT(!fs::exists(work));  // it says so before anything is built
            EXPECT(rsob::read_file(g_dir / "output.txt").find("precious.cpp") != std::string::npos);
        }
        fs::create_symlink(precious, link);
        EXPECT_EQ(start(link), 2);
        EXPECT_EQ(rsob::read_file(precious), package);
        fs::remove(link);
        fs::create_symlink(g_dir / "not-there.json", link);
        EXPECT_EQ(start(link), 2);
        EXPECT(!fs::exists(g_dir / "not-there.json"));
        EXPECT_EQ(start(g_dir), 2);

        // a new file, the same once more, an empty one, and a report of version 3.0.0
        EXPECT_EQ(start(file), 0);
        const std::string first = rsob::read_file(file);
        EXPECT(Json::parse(first)["complete"].boolean);
        EXPECT_EQ(start(file), 0);
        EXPECT(Json::parse(rsob::read_file(file))["complete"].boolean);
        write(file, "");
        EXPECT_EQ(start(file), 0);
        std::string old = first;
        const std::string tool = "  \"tool\": \"rsOtherBuild\",\n";
        EXPECT(old.find(tool) != std::string::npos);
        if (old.find(tool) != std::string::npos) old.erase(old.find(tool), tool.size());
        write(file, old + std::string(100000, ' '));
        EXPECT_EQ(start(file), 0);
        EXPECT(rsob::read_file(file).size() < 50000);
        EXPECT_EQ(start("/dev/null"), 0);
        // a file that takes the place while the check runs: a test of the project writes it
        fs::remove(file);
        rsob::run({{g_program, g_project, "--work", work.string(), "--only", other_char, "--json", file.string(), "--", "-DCASE=writes_the_report", "-DREPORT=" + file.string()}, {{"CXX", "g++"}, {"CC", "gcc"}}, {}, g_dir / "output.txt", 0});
        EXPECT_EQ(rsob::read_file(file), "mine\n");
        for (const auto& p : {file, precious, link, work}) fs::remove_all(p);
    }},
    {"ninja_says_nothing", [] {
        // Ninja is asked what the build writes, so that nothing outside is replaced. Without an answer it builds nothing, and Make does.
        const fs::path bin = g_dir / "bin";
        fs::create_directories(bin);
        std::ofstream(bin / "ninja") << "#!/bin/sh\nfor a; do [ \"$a\" = targets ] && exit 1; done\nexec " << rsob::find_program("ninja") << " \"$@\"\n";
        fs::permissions(bin / "ninja", fs::perms::owner_all);
        const std::string path = std::getenv("PATH");
        setenv("PATH", (bin.string() + ":" + path).c_str(), 1);
        Got g = check("clean", {"--only", other_char});
        setenv("PATH", path.c_str(), 1);
        EXPECT_EQ(g.code, 0);
        EXPECT(!g.setting(other_char)["configure"].array.empty());
        bool make = false;
        for (const Json& word : g.setting(other_char)["configure"].array) make |= word.string == "Unix Makefiles";
        EXPECT(make);
    }},
    {"clean", [] {
        Got g = check("clean", {"--strict"});
        EXPECT_EQ(g.code, 0);
        EXPECT(g.json["complete"].boolean);
        for (const Json& s : g.json["settings"].array) EXPECT_EQ(s["status"].string, "no difference");
        EXPECT_EQ(g.json["settings"].array.size(), 9u);
        EXPECT(!fs::exists(g_dir / "work" / "normal"));
    }},
    {"build_folder_in_source", [] {
        Got g = check("reads_from_above", {"--only", other_char, "--only", "other-compiler", "--only", "dirty-heap"});
        EXPECT_EQ(g.code, 1);
        EXPECT_EQ(g.found(other_char), "sign_above:fails");
        EXPECT_EQ(g.found("dirty-heap"), "");
        EXPECT_EQ(g.found("other-compiler"), "");
        EXPECT_EQ(g.setting("other-compiler")["tests_run"].number, 2.0);
        EXPECT_EQ(g.found("other-compiler", "not_counted"), "helper_above:missing parts");
        EXPECT(g.json["source_copied"].boolean);
        EXPECT(g.text.find("done inside it") != std::string::npos);
        EXPECT(!fs::exists(fs::path(g_project) / "build"));
        // what the report tells the reader to run has to exist
        EXPECT(g.text.find("ctest --test-dir " + (g_dir / "work" / other_char / "source/project/build").string()) != std::string::npos);
        EXPECT(fs::exists(g_dir / "work" / other_char / "source/project/build/CTestTestfile.cmake"));
        EXPECT_EQ(check("reads_from_above", only_char, {"-G", "Unix Makefiles"}).found(other_char), "sign_above:fails");
        // it did not help here, and the message says that it was tried
        g = check("all_failing", only_char);
        EXPECT_EQ(g.code, 2);
        EXPECT(g.text.find("It was also tried with the build folder inside a copy of the source folder.") != std::string::npos);
    }},
    {"ninja_gives_up", [] {
        // the project is built with Make then
        Got g = check("missing_input", only_char);
        EXPECT_EQ(g.found(other_char), "sign:fails");
        EXPECT(g.text.find("ninja: ") == std::string::npos);
        EXPECT(g.text.find("No rule to make target") != std::string::npos);
        EXPECT(!g.json["complete"].boolean);
        g = check("made_twice", {"--only", other_char, "--strict"});
        EXPECT_EQ(g.found(other_char), "sign:fails");
        EXPECT(g.json["complete"].boolean);
    }},
    {"not_applied", [] {
        Got g = check("pinned", {"--only", other_char, "--only", "stack-pattern", "--only", other_math});
        EXPECT_EQ(g.code, 0);
        for (const std::string& s : {other_char, std::string("stack-pattern"), other_math}) EXPECT_EQ(g.status(s), "not applied");
        EXPECT(g.setting(other_char)["note"].string.find(arm ? "-funsigned-char" : "-fsigned-char") != std::string::npos);
        EXPECT(g.setting(other_math)["note"].string.find(arm ? "-ffp-contract=fast" : "-ffp-contract=off") != std::string::npos);
        EXPECT(!g.json["complete"].boolean);
        EXPECT(g.text.find("Not everything was checked") != std::string::npos);
        EXPECT_EQ(check("pinned", {"--only", other_char, "--strict"}).code, 3);
        // without optimisation nothing is fused, whatever else the project passes
        g = check("not_optimised", {"--only", "fused-math"});
        EXPECT_EQ(g.setting(other_math)["note"].string, arm ? "the normal build already does this" : "the project uses no optimisation");
    }},
    {"partly_applied", [] {
        Got g = check("pinned_half", only_char);
        EXPECT_EQ(g.found(other_char), "sign:fails");
        EXPECT_EQ(g.setting(other_char)["files_applied"].number, 1.0);
        EXPECT_EQ(g.setting(other_char)["files"].number, 2.0);
        EXPECT(g.text.find("applied to 1 of 2 source files") != std::string::npos);
        EXPECT(!g.json["complete"].boolean);
    }},
    {"second_route", [] {
        // CMAKE_CXX_FLAGS is overwritten, the per-configuration variable still works
        EXPECT_EQ(check("overwritten", only_char).found(other_char), "sign:fails");
        EXPECT_EQ(check("overwritten", only_char, {"-DCMAKE_BUILD_TYPE=Debug"}).found(other_char), "sign:fails");
        EXPECT_EQ(check("overwritten_debug", only_char).found(other_char), "sign:fails");
        EXPECT_EQ(check("overwritten_all", only_char).status(other_char), "not applied");
    }},
    {"same_as_normal", [] {
        Got g = check("already", only_char);
        EXPECT_EQ(g.code, 0);
        EXPECT_EQ(g.status(other_char), "same as normal");
    }},
    {"chain", [] {
        // the repeats have to run the tests that this one depends on
        Got g = check("chain", only_char);
        EXPECT_EQ(g.found(other_char), "uses:fails");
        EXPECT_EQ(g.found(other_char, "not_counted"), "");
        EXPECT(g.text.find("-R '^(makes|passes_on|uses)$'") != std::string::npos);
    }},
    {"hang", [] {
        Got g = check("hang", {"--only", other_char, "--test-timeout", "3"});
        EXPECT_EQ(g.code, 1);
        EXPECT_EQ(g.found(other_char), "eof:hangs");
        EXPECT_EQ(g.setting(other_char)["findings"].array.at(0)["changed_failed"].number, 3.0);
    }},
    {"too_slow", [] {
        Got g = check("slow", {"--only", other_char, "--test-timeout", "3"});
        EXPECT_EQ(g.code, 0);
        EXPECT_EQ(g.found(other_char), "");
        EXPECT_EQ(g.found(other_char, "not_counted"), "slow:too slow");
        EXPECT_EQ(g.status(other_char), "partly checked");
    }},
    {"unsteady", [] {
        Got g = check("unsteady", only_char);
        EXPECT_EQ(g.code, 0);
        EXPECT_EQ(g.found(other_char), "");
        EXPECT_EQ(g.found(other_char, "not_counted"), "now_and_then:unsteady");
        g = check("unsteady_normal", only_char);
        EXPECT_EQ(g.code, 0);
        EXPECT_EQ(g.json["normal"]["unsteady"].array.at(0).string, "every_other_run");
        EXPECT_EQ(g.setting(other_char)["tests_expected"].number, 1.0);
        EXPECT(g.text.find("unsteady, left out: every_other_run") != std::string::npos);
    }},
    {"build_fails", [] {
        // code that compiles only where char is as usual will not compile on the other kind of machine
        Got g = check("nobuild", only_char);
        EXPECT_EQ(g.code, 1);
        EXPECT_EQ(g.status(other_char), "found");
        EXPECT_EQ(g.found(other_char), "assumes_signed.cpp:does not build");
        EXPECT(g.text.find("assumes_signed.cpp does not build with " + other_char) != std::string::npos);
        EXPECT(fs::exists(g_dir / "work" / other_char / "build/CTestTestfile.cmake"));
        // a file that does not compile hides nothing else
        g = check("nobuild_and_more", only_char);
        EXPECT_EQ(g.found(other_char), "assumes_signed.cpp:does not build sign:fails");
        // another compiler has other warnings and other gaps, so there it is only mentioned
        Got c = check("needs_gcc", {"--only", "other-compiler"});
        EXPECT_EQ(c.code, 0);
        EXPECT_EQ(c.status("other-compiler"), "partly checked");
        g = check("nobuild", only_char);
        EXPECT_EQ(g.setting(other_char)["tests_run"].number, 1.0);
        EXPECT(!g.setting(other_char)["built_fully"].boolean);
        EXPECT(g.text.find("does not build only here") != std::string::npos);
        EXPECT(g.setting(other_char)["error"].string.find("char has to be as usual") != std::string::npos);
        g = check("noconfigure", only_char);
        EXPECT_EQ(g.code, 0);
        EXPECT_EQ(g.status(other_char), "did not configure");
        EXPECT(g.setting(other_char)["error"].string.find("char has to be as usual") != std::string::npos);
    }},
    {"cpu_flags_to_blame", [] {
        if (arm) return;  // no CPU flags are changed there
        Got g = check("wide", {"--only", other_math});
        EXPECT_EQ(g.found(other_math), "wide:fails");
        EXPECT(g.setting(other_math)["note"].string.find("-march=x86-64-v3 and not fusing") != std::string::npos);
    }},
    {"fast", [] {
        // a clean project is settled in one build
        Got g = check("clean", {"--fast", "--strict"});
        EXPECT_EQ(g.code, 0);
        EXPECT(g.json["complete"].boolean);
        EXPECT_EQ(g.setting(other_char)["together"].array.size(), 4u);
        EXPECT_EQ(g.setting("other-compiler")["together"].array.size(), 0u);
        EXPECT_EQ(g.setting("reverse-init")["files_applied"].number, 1.0);
        EXPECT(g.text.find("Tried in one build") != std::string::npos);
        // a difference is still pinned on the right setting
        g = check("planted", {"--fast"});
        EXPECT_EQ(g.code, 1);
        EXPECT_EQ(g.found(other_char), "sign:fails");
        EXPECT_EQ(g.found("stack-pattern"), "stack:fails");
        EXPECT_EQ(g.found(other_math), "fused:fails");
        EXPECT_EQ(g.found("reverse-init"), "globals:fails");
        EXPECT_EQ(g.setting(other_char)["together"].array.size(), 0u);
        // sharing a build does not hide that a setting was cancelled
        g = check("pinned_ok", {"--fast"});
        EXPECT_EQ(g.code, 0);
        for (const std::string& s : {other_char, std::string("stack-pattern"), other_math}) EXPECT_EQ(g.status(s), "not applied");
        EXPECT_EQ(g.status("reverse-init"), "no difference");
        EXPECT(!g.json["complete"].boolean);
        EXPECT_EQ(check("overwritten", {"--fast"}).found(other_char), "sign:fails");
        // a program that a test leaves behind is not one that should have been linked with LLD
        EXPECT_EQ(check("leaves_a_program", {"--fast"}).setting("reverse-init")["files"].number, 1.0);
        // a file that does not build is still reported
        EXPECT_EQ(check("nobuild", {"--fast"}).found(other_char), "assumes_signed.cpp:does not build");
    }},
    {"ccache", [] {
        if (rsob::find_program("ccache").empty()) { EXPECT_EQ(check("clean", {"--ccache"}).code, 2); return; }
        setenv("CCACHE_DIR", (g_dir / "cache").c_str(), 1);
        // with -g ccache would keep the build folders apart unless told otherwise
        Got g = check("planted", {"--ccache"}, {"-DCMAKE_CXX_FLAGS=-g"});
        EXPECT_EQ(g.found(other_char), "sign:fails");
        EXPECT_EQ(g.found("stack-pattern"), "stack:fails");
        EXPECT_EQ(g.found(other_math), "fused:fails");
        EXPECT_EQ(g.found("reverse-init"), "globals:fails");
        for (const Json& s : g.json["settings"].array) EXPECT_EQ(s["files"].number, s["files_applied"].number);
        // reverse-init only links differently, so its nine files come from the normal build
        std::string stats = rsob::capture({"ccache", "--print-stats"});
        EXPECT(stats.find("direct_cache_hit\t9") != std::string::npos);
    }},
    {"separate_target", [] {
        Got g = check("separate_target", only_char);
        EXPECT_EQ(g.code, 2);
        EXPECT(g.text.find("1 test could not start because its program was not built") != std::string::npos);
        EXPECT(g.text.find("--target") != std::string::npos);
        EXPECT_EQ(check("separate_target", {"--only", other_char, "--target", "build_tests"}).found(other_char), "sign:fails");
        EXPECT_EQ(check("separate_target", {"--fast", "--target", "all", "--target", "build_tests"}).found(other_char), "sign:fails");
        // the command to repeat the build has the target too
        g = check("separate_target", {"--only", other_char, "--target", "build_tests"});
        std::string build;
        for (const Json& a : g.setting(other_char)["build"].array) build += a.string + " ";
        EXPECT(build.find("--target all build_tests ") != std::string::npos);
    }},
    {"names_of_the_other_kind", [] {
        // one command line for both kinds of machine
        Got g = check("clean", {"--only", arm ? "unsigned-char" : "signed-char"});
        EXPECT_EQ(g.code, 0);
        EXPECT_EQ(g.json["settings"].array.size(), 1u);
        EXPECT_EQ(g.status(other_char), "no difference");
    }},
    {"normal_build_failures", [] {
        Got g = check("failing", only_char);
        EXPECT_EQ(g.code, 0);
        EXPECT_EQ(g.json["normal"]["failing"].array.at(0).string, "broken");
        g = check("all_failing", only_char);
        EXPECT_EQ(g.code, 2);
        EXPECT(g.text.find("nothing to compare") != std::string::npos);
        // the same broken file is not held against the setting
        g = check("never_builds", only_char);
        EXPECT_EQ(g.code, 0);
        EXPECT_EQ(g.status(other_char), "no difference");
        EXPECT(g.json["normal"]["build_error"].string.find("syntax_error.cpp") != std::string::npos);
        EXPECT(!g.json["complete"].boolean);
        g = check("no such case", only_char);
        EXPECT_EQ(g.code, 2);
        EXPECT(g.text.find("does not configure") != std::string::npos);
    }},
    {"nothing_linked", [] {
        // LLD can't have changed anything where nothing is linked
        for (const char* mode : {"--strict", "--fast"}) {
            Got g = check("only_a_script", {"--only", "reverse-init", "--only", "stack-pattern", mode});
            EXPECT_EQ(g.status("reverse-init"), "not applied");
            EXPECT(g.setting("reverse-init")["note"].string.find("links no program") != std::string::npos);
            EXPECT_EQ(g.status("stack-pattern"), "no difference");
        }
    }},
    {"programs_in_source", [] {
        // every build would overwrite the program of the last one, the normal one included
        const std::string original = g_project;
        const fs::path mine = g_dir / "project";
        fs::copy(original, mine, fs::copy_options::recursive);
        fs::create_directories(mine / "old-build");
        std::ofstream(mine / "old-build/CMakeCache.txt") << "\n";
        // what an earlier build of the user's has put there
        fs::create_directories(mine / "bin");
        std::ofstream(mine / "bin/sign") << "keep me\n";
        g_project = mine.string();
        for (const std::vector<std::string>& options : {std::vector<std::string>{}, {"--fast"}}) {
            Got g = check("into_source", options);
            EXPECT_EQ(g.code, 1);
            EXPECT_EQ(g.found(other_char), "sign:fails");
            EXPECT_EQ(g.found("stack-pattern"), "");
            EXPECT_EQ(g.found("no-asserts"), "work_in_assert:fails");
            EXPECT_EQ(g.found(other_char, "not_counted"), "");
            // the program of another build must not stand in for the one that did not build
            EXPECT_EQ(g.found("other-compiler"), "");
            EXPECT_EQ(g.setting("other-compiler")["tests_run"].number, 2.0);
            EXPECT_EQ(g.setting("other-compiler")["error"].string.find("project/gcc_only.cpp") != std::string::npos, true);
            EXPECT(fs::exists(g_dir / "work" / other_char / "source/project/bin/sign"));
            EXPECT(!fs::exists(g_dir / "work" / other_char / "source/project/old-build"));
            EXPECT(!fs::exists(g_dir / "work/reverse-init"));
        }
        for (const char* mode : {"--strict", "--fast"})
            EXPECT_EQ(check("into_source", {"--only", other_char, "--only", "stack-pattern", mode}, {"-DALREADY=ON"}).status(other_char), "same as normal");
        EXPECT_EQ(rsob::read_file(mine / "bin/sign"), "keep me\n");
        EXPECT(!fs::exists(mine / "bin/gcc_only"));
        check("into_source", only_char, {"-G", "Unix Makefiles"});
        EXPECT_EQ(rsob::read_file(mine / "bin/sign"), "keep me\n");
        if (!rsob::find_program("ninja").empty()) check("writes_a_header", only_char);
        EXPECT_EQ(rsob::read_file(mine / "ok.cpp"), rsob::read_file(fs::path(original) / "ok.cpp"));
        // the folder can also come from the command line
        EXPECT_EQ(check("pinned_half", only_char, {"-DCMAKE_RUNTIME_OUTPUT_DIRECTORY=" + (mine / "out").string()}).found(other_char), "sign:fails");
        // seen from inside the project, the copies must not hold each other
        fs::remove_all(g_dir / "work");
        fs::path json = g_dir / "inside.json";
        rsob::run({{g_program, ".", "--only", other_char, "--json", json.string(), "--", "-DCASE=into_source"}, {{"CXX", "g++"}, {"CC", "gcc"}}, mine, g_dir / "inside.txt", 0});
        Got g;
        g.json = Json::parse(rsob::read_file(json));
        EXPECT_EQ(g.found(other_char), "sign:fails");
        EXPECT(!fs::exists(mine / "rsotherbuild-work" / other_char / "source/project/rsotherbuild-work"));
        g_project = original;
    }},
    {"writes_to_source", [] {
        // Whatever the project does to its source folder happens in a copy, also if nobody was told before.
        const std::string original = g_project;
        std::vector<std::vector<std::string>> generators = {{"-G", "Unix Makefiles"}};
        if (!rsob::find_program("ninja").empty()) generators.push_back({"-G", "Ninja"});
        const fs::path mine = g_dir / "project", header = mine / "made.h", link = mine / "link";
        auto fresh = [&] {
            fs::remove_all(mine);
            fs::copy(original, mine, fs::copy_options::recursive);
            std::ofstream(header) << "// mine\n";
            fs::create_symlink("sign.cpp", link);
        };
        auto untouched = [&] { return rsob::read_file(header) == "// mine\n" && fs::is_symlink(link) && fs::read_symlink(link) == "sign.cpp"; };
        g_project = mine.string();
        for (const auto& generator : generators)
            for (const char* which : {"makes_a_header", "makes_a_header_unsaid", "configures_a_header", "test_makes_a_header", "removes_a_header", "turns_a_link"}) {
                fresh();
                Got g = check(which, only_char, generator);
                EXPECT_EQ(g.found(other_char), "sign:fails");
                EXPECT(g.json["source_copied"].boolean);
                EXPECT(untouched());
                // This one can only be built where it is. Then the normal build may write there, as when the user builds
                // it, but not a changed one, and nothing is built if it is known before.
                fresh();
                fs::create_directories(g_dir / "beside");
                std::ofstream(g_dir / "beside/CMakeLists.txt") << "\n";
                auto more = generator;
                more.push_back("-DBESIDE=ON");
                g = check(which, only_char, more);
                EXPECT_EQ(g.code, 2);
                EXPECT(g.text.find("in a copy of the source folder") != std::string::npos);
                EXPECT(rsob::read_file(header).find("-char") == std::string::npos);
                if (std::string(which) == "makes_a_header") EXPECT(untouched());
                fs::remove_all(g_dir / "beside");
            }
        // one that leaves its folder alone is checked there
        fresh();
        fs::create_directories(g_dir / "beside");
        std::ofstream(g_dir / "beside/CMakeLists.txt") << "\n";
        Got g = check("names", only_char, {"-DBESIDE=ON"});
        EXPECT_EQ(g.code, 1);
        EXPECT(!g.json["source_copied"].boolean);
        EXPECT(g.text.find("so it was built where it is") != std::string::npos);
        EXPECT(untouched());
        g_project = original;
    }},
    {"writes_elsewhere", [] {
        // a program in a folder that is not the project's would be replaced by each changed build
        fs::create_directories(g_dir / "bin");
        std::ofstream(g_dir / "bin/sign") << "keep me\n";
        const std::string to = "-DCMAKE_RUNTIME_OUTPUT_DIRECTORY=" + (g_dir / "bin").string();
        for (const auto& more : std::vector<std::vector<std::string>>{{to}, {to, "-G", "Unix Makefiles"}}) {
            Got g = check("makes_a_header_unsaid", only_char, more);
            EXPECT_EQ(g.code, 2);
            EXPECT(g.text.find((g_dir / "bin/sign").string()) != std::string::npos);
            EXPECT_EQ(rsob::read_file(g_dir / "bin/sign"), "keep me\n");
        }
    }},
    {"package_registry", [] {
        // CMake can keep a list of builds in the home folder, where other projects look for packages
        const fs::path home = g_dir / "home";
        fs::create_directories(home);
        setenv("HOME", home.c_str(), 1);
        EXPECT_EQ(check("registers_itself", only_char).found(other_char), "sign:fails");
        EXPECT(fs::is_empty(home));
    }},
    {"floods", [] {
        // ctest keeps what a test prints, so one that never stops would take all the memory there is
        Got g = check("floods", only_char);
        EXPECT_EQ(g.found(other_char), "sign:fails");
        EXPECT_EQ(g.found(other_char, "not_counted"), "floods:killed");
        EXPECT(g.text.find("printed too much") != std::string::npos);
    }},
    {"tests_switched_off", [] {
        // names the options that look like the reason
        Got g = check("tests_off", only_char);
        EXPECT_EQ(g.code, 2);
        EXPECT(g.text.find("no tests in the normal build. This option is off: SAMPLE_TESTS. Try -- -DSAMPLE_TESTS=ON\n") != std::string::npos);
        g = check("tests_off", only_char, {"-DSAMPLE_TESTS=ON"});
        EXPECT_EQ(g.status(other_char), "no difference");
    }},
    {"drop_objects", [] {
        auto objects = [] {
            size_t n = 0;
            for (const auto& e : fs::recursive_directory_iterator(g_dir / "work")) n += e.path().extension() == ".o";
            return n;
        };
        for (bool drop : {false, true}) {
            std::vector<std::string> options = {"--only", other_char, "--only", "reverse-init", "--keep"};
            if (drop) options.push_back("--drop-objects");
            Got g = check("planted", options);
            EXPECT_EQ(g.found(other_char), "sign:fails");
            EXPECT_EQ(g.found("reverse-init"), "globals:fails");
            // one file of the project itself has such a name, and a test reads it
            EXPECT_EQ(g.json["normal"]["failing"].array.size(), 0u);
            EXPECT_EQ(objects(), drop ? 3u : 30u);
        }
    }},
    {"disk_full", [] {
        // a compiler that has no room to write says nothing about the code
        fs::path compiler = g_dir / "g++-no-room";
        std::ofstream(compiler) << "#!/bin/sh\ncase \"$*\" in *-f" << other_char << "*sign.cpp*)\n"
                                << "  echo \"x.s: error: not written\" >&2; echo \"/tmp/x.s: Fatal error: can't fill 256 bytes in section .data of sign.o: 'No space left on device'\" >&2; exit 1;;\nesac\nexec g++ \"$@\"\n";
        fs::permissions(compiler, fs::perms::owner_all);
        Got g = check("pinned_half", {"--only", other_char, "--cxx", compiler.string(), "--cc", "gcc"});
        EXPECT_EQ(g.code, 0);
        EXPECT_EQ(g.found(other_char), "");
        EXPECT(!g.json["complete"].boolean);
        EXPECT(g.text.find("No space left on device") != std::string::npos);
    }},
    {"lto", [] {
        // LLD can't read what GCC writes with -flto, so there is no program to test
        for (const char* mode : {"--strict", "--fast"}) {
            Got g = check("lto", {"--only", "reverse-init", "--only", "stack-pattern", mode});
            EXPECT_EQ(g.found("reverse-init"), "");
            EXPECT_EQ(g.status("reverse-init"), "not available");
            EXPECT(g.setting("reverse-init")["note"].string.find("-flto") != std::string::npos);
            EXPECT_EQ(g.status("stack-pattern"), "no difference");
        }
        EXPECT_EQ(check("lto_fat", {"--only", "reverse-init"}).status("reverse-init"), "no difference");
        EXPECT_EQ(check("lto", {"--only", "reverse-init", "--cxx", "clang++"}, {"-DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=lld"}).status("reverse-init"), "no difference");
    }},
    {"killed", [] {
        // nobody kills a test but the system, when the memory is gone
        Got g = check("killed", {"--only", "dirty-heap"});
        EXPECT_EQ(g.code, 0);
        EXPECT_EQ(g.found("dirty-heap"), "");
        EXPECT_EQ(g.found("dirty-heap", "not_counted"), "killed_when_dirty:killed");
        EXPECT(!g.json["complete"].boolean);
    }},
    {"library_not_found", [] {
        // the program never started, so nothing in it can be wrong
        Got g = check("library_not_found", {"--only", "other-compiler"});
        EXPECT_EQ(g.code, 0);
        EXPECT_EQ(g.found("other-compiler"), "");
        EXPECT_EQ(g.found("other-compiler", "not_counted"), "ok:not started");
        EXPECT(g.text.find("could not start, because a shared library was not found") != std::string::npos);
        // it was the only one that passes normally
        EXPECT(g.text.find("in 0 tests") == std::string::npos);
        EXPECT(!g.json["complete"].boolean);
    }},
    {"parts_missing", [] {
        // the test fails because a program is not there, which says nothing about the code
        for (const char* which : {"needs_helper", "needs_helper_and_more"}) {
            Got g = check(which, {"--only", "other-compiler", "--jobs", "1"});
            EXPECT_EQ(g.code, 0);
            EXPECT_EQ(g.found("other-compiler"), "");
            EXPECT_EQ(g.found("other-compiler", "not_counted"), "starts_helper:missing parts");
            EXPECT(g.setting("other-compiler")["error"].string.find("written for GCC") != std::string::npos);
            EXPECT(!g.json["complete"].boolean);
        }
    }},
    {"parts_missing_elsewhere", [] {
        // the program of this test is whole, and the normal build passes it without the missing file too
        Got g = check("gap_elsewhere", {"--only", "other-compiler", "--only", "no-asserts"});
        EXPECT_EQ(g.code, 1);
        EXPECT_EQ(g.found("other-compiler"), "order:fails");
        EXPECT_EQ(g.found("other-compiler", "not_counted"), "");
        EXPECT(g.setting("other-compiler")["findings"].array.at(0)["passes_with_the_same_gaps"].boolean);
        EXPECT(g.text.find("passes without the files that are missing") != std::string::npos);
        EXPECT(!g.json["complete"].boolean);
        // the normal build is whole again afterwards
        EXPECT(fs::exists(g_dir / "work/normal/build/gcc_only"));
        EXPECT_EQ(g.found("no-asserts"), "work_in_assert:fails");
        EXPECT(!g.setting("no-asserts")["findings"].array.at(0)["passes_with_the_same_gaps"].boolean);
        EXPECT(!fs::exists(g_dir / "work/normal-set-aside"));
        // a run that was stopped can leave one with folders that are read-only
        fs::create_directories(g_dir / "work/normal-set-aside/locked/below");
        fs::permissions(g_dir / "work/normal-set-aside/locked", fs::perms::owner_read | fs::perms::owner_exec);
        EXPECT_EQ(check("clean", only_char).code, 0);
    }},
    {"parts_missing_wrong_content", [] {
        Got g = check("gap_wrong_content", {"--only", "other-compiler"});
        EXPECT_EQ(g.found("other-compiler"), "order:fails order_and_file:fails");
        // Make deletes what a failed step has made, so there the first of these has no program and does not run
        const bool deleted = !fs::exists(g_dir / "work/other-compiler/build/ok");
        EXPECT_EQ(g.found("other-compiler", "not_counted"), std::string(deleted ? "" : "ok:missing parts ") + "reads_hidden:missing parts reads_stopped:missing parts");
        EXPECT_EQ(g.text.find("1 of 5 did not run") != std::string::npos, deleted);
    }},
    {"parts_missing_leftovers", [] {
        // passes in the copy of the normal build, but only because it closes the gap there
        for (const char* objects : {"-DGAP_IN_OBJECTS=OFF", "-DGAP_IN_OBJECTS=ON"}) {
            Got c = check("gap_closes", {"--only", "other-compiler"}, {objects});
            EXPECT_EQ(c.found("other-compiler"), "");
            EXPECT_EQ(c.found("other-compiler", "not_counted"), "builds:missing parts");
        }
        Got g = check("gap_with_leftovers", {"--only", "other-compiler", "--only", "no-asserts"});
        EXPECT_EQ(g.found("other-compiler"), "");
        EXPECT_EQ(g.found("other-compiler", "not_counted"), "reads:missing parts writes:missing parts");
        // what the tests had left in the normal build is still there
        EXPECT_EQ(rsob::read_file(g_dir / "work/normal/build/left.txt"), "done\n");
        EXPECT_EQ(g.found("no-asserts"), "work_in_assert:fails");
    }},
    {"build_timeout", [] {
        Got g = check("slow_build", {"--only", other_char, "--build-timeout", "8"});
        EXPECT_EQ(g.code, 0);
        EXPECT_EQ(g.found(other_char), "");
        EXPECT_EQ(g.found(other_char, "not_counted"), "reads_data:missing parts reads_half:missing parts");
        EXPECT_EQ(g.setting(other_char)["error"].string, "stopped after 8 s, the limit of --build-timeout");
        // the same words when it is the normal build that runs out of time
        g = check("slow_normal_build", {"--only", other_char, "--build-timeout", "8"});
        EXPECT(g.text.find("build errors: stopped after 8 s, the limit of --build-timeout") != std::string::npos);
    }},
    {"odd_test_names", [] {
        Got g = check("names", only_char);
        EXPECT_EQ(g.found(other_char), "a.b [x](1)+:fails a.b [x](1)+ $5 c|d:fails");
    }},
    {"asserts_stay_on", [] {
        EXPECT_EQ(check("asserts", only_char).found(other_char), "asserts:fails");
        // switching asserts off in the shared build would hide this
        EXPECT_EQ(check("asserts", {"--fast"}).found(other_char), "asserts:fails");
    }},
    {"crash", [] {
        // a test that dies has nothing to say, so the report has to
        Got g = check("crash", only_char);
        EXPECT_EQ(g.found(other_char), "crashes:fails");
        EXPECT(g.text.find(other_char + ": failed 3 of 3 (SEGFAULT)") != std::string::npos);
        EXPECT_EQ(g.setting(other_char)["findings"].array.at(0)["reason"].string, "SEGFAULT");
        EXPECT(check("planted", only_char).text.find(other_char + ": failed 3 of 3\n") != std::string::npos);
    }},
    {"no_asserts", [] {
        const std::vector<std::string> only = {"--only", "no-asserts"};
        EXPECT_EQ(check("keeps_asserts", only).status("no-asserts"), "not applied");
        Got g = check("clean", only, {"-DCMAKE_BUILD_TYPE=Release"});
        EXPECT_EQ(g.status("no-asserts"), "same as normal");
        // a test that is nothing but asserts passes without checking anything
        EXPECT_EQ(check("asserts", only).status("no-asserts"), "no difference");
    }},
    {"repeat_limit", [] {
        Got g = check("many", {"--only", other_char, "--max-repeat", "2"});
        EXPECT_EQ(g.found(other_char), "sign1:fails sign2:fails");
        EXPECT_EQ(g.setting(other_char)["not_repeated"].array.size(), 3u);
    }},
    {"own_flags_are_kept", [] {
        // the flags the user passes stay, and win: whoever builds with -fsigned-char has settled the question
        for (const char* options : {"--strict", "--fast"}) {
            Got pinned = check("planted", {"--only", other_char, "--only", "stack-pattern", options}, {std::string("-DCMAKE_CXX_FLAGS=-f") + (arm ? "unsigned" : "signed") + "-char"});
            EXPECT_EQ(pinned.status(other_char), "not applied");
        }
        Got g = check("planted", only_char, {"-DCMAKE_CXX_FLAGS=-DMINE=1"});
        std::string all;
        for (const Json& a : g.setting(other_char)["configure"].array) all += a.string + "\n";
        EXPECT(all.find("-DCMAKE_CXX_FLAGS=-f" + other_char + " -DMINE=1\n") != std::string::npos);
    }},
    {"missing_compiler", [] {
        Got g = check("clean", {"--only", "other-compiler", "--other-cxx", "/no/such/compiler"});
        EXPECT_EQ(g.code, 0);
        EXPECT_EQ(g.status("other-compiler"), "not available");
        EXPECT(!g.json["complete"].boolean);
    }},
    {"tests_in_a_subfolder", [] {
        Got g = check("tests_in_a_subfolder", only_char);
        EXPECT_EQ(g.code, 1);
        EXPECT_EQ(g.found(other_char), "sign:fails");
        EXPECT_EQ(g.json["normal"]["passing"].array.size(), 2u);
        // the command in the report has to find the test too
        EXPECT(g.text.find("/subfolder -j 1") != std::string::npos);
    }},
    {"tests_in_two_subfolders", [] {
        // checking only one of them would look like a full result
        Got g = check("tests_in_two_subfolders", only_char);
        EXPECT_EQ(g.code, 2);
        EXPECT(g.text.find("Tests are registered in 2 separate folders") != std::string::npos);
    }},
    {"wrong_way_round", [] {
        // fails in the normal build and passes with a setting: said, but not a finding
        for (const std::vector<std::string>& options : {std::vector<std::string>{"--only", "no-asserts"}, {"--fast", "--skip", "other-compiler"}}) {
            Got g = check("needs_no_asserts", options);
            EXPECT_EQ(g.code, 0);
            EXPECT_EQ(g.setting("no-asserts")["passes_only_here"].array.size(), 1u);
            EXPECT(g.text.find("needs_ndebug fails in the normal build and passes with no-asserts") != std::string::npos);
            EXPECT(g.text.find("broken fails in") == std::string::npos);
        }
        // the shared build of --fast can't say which setting it was, so each gets its own
        Got g = check("needs_other_char", {"--fast", "--only", other_char, "--only", "stack-pattern"});
        EXPECT_EQ(g.code, 0);
        EXPECT_EQ(g.setting(other_char)["passes_only_here"].array.size(), 2u);
        EXPECT(g.text.find("2 tests that fail normally pass here") != std::string::npos);
        EXPECT_EQ(g.setting("stack-pattern")["passes_only_here"].array.size(), 0u);
        // past the limit they are still mentioned
        fs::path md = g_dir / "summary.md";
        g = check("needs_other_char", {"--only", other_char, "--max-repeat", "1", "--markdown", md.string()});
        EXPECT_EQ(g.setting(other_char)["passes_only_here"].array.size(), 1u);
        EXPECT_EQ(g.setting(other_char)["passes_not_repeated"].array.size(), 1u);
        EXPECT(g.text.find("1 more passed only here and were not repeated") != std::string::npos);
        EXPECT(rsob::read_file(md).find("fail in the normal build and pass with `" + other_char + "`: needs") != std::string::npos);
    }},
    {"command_line", [] {
        EXPECT_EQ(check("clean", {"--only", "no-such-setting"}).code, 2);
        EXPECT_EQ(check("clean", {"--jobs", "0"}).code, 2);
        EXPECT_EQ(check("clean", {"-jx"}).code, 2);
        EXPECT_EQ(check("clean", {"--bogus"}).code, 2);
        EXPECT_EQ(check("clean", {"-j2", "--only=" + other_char}).code, 0);
        EXPECT_EQ(check("clean", {"--keep=no", "--only", other_char}).code, 2);
        EXPECT_EQ(check("clean", {"--only", other_char, "--json", (g_dir / "no-such-folder/r.json").string()}).code, 2);
        EXPECT(rsob::read_file(g_dir / "output.txt").find("normal build") == std::string::npos);
        // nothing to check is no good news
        EXPECT_EQ(check("clean", {"--only", other_char, "--skip", other_char}).code, 2);
        for (const char* empty : {"--json=", "--markdown=", "--cxx=", "--other-cxx=", "--target="}) EXPECT_EQ(check("clean", {"--only", other_char, empty}).code, 2);
        // flags for the make that started this are not for the builds here
        setenv("MAKEFLAGS", "-n", 1);
        EXPECT_EQ(check("planted", {"--only", other_char}, {"-G", "Unix Makefiles"}).code, 1);
        unsetenv("MAKEFLAGS");
        // without output, its text must not land in a file that is opened instead
        fs::remove_all(g_dir / "new-work");
        rsob::run({{"sh", "-c", "exec \"$@\" <&- >&- 2>&-", "sh", g_program, g_project, "--only", other_char, "--work", (g_dir / "new-work").string(), "--", "-DCASE=clean"}, {}, {}, {}, 0});
        EXPECT_EQ(rsob::read_file(g_dir / "new-work/.rsotherbuild"), "Folder used by rsotherbuild. It can be deleted.\n");
        // the work folder is made by the run, so a report may go there
        fs::remove_all(g_dir / "new-work");
        EXPECT_EQ(rsob::run({{g_program, g_project, "--only", other_char, "--work", (g_dir / "new-work").string(), "--json", (g_dir / "new-work/r.json").string(), "--", "-DCASE=clean"}, {}, {}, {}, 0}).code, 0);
        EXPECT(fs::exists(g_dir / "new-work/r.json"));
        // nobody reads the text, and the file is written all the same
        rsob::run({{"sh", "-c", "\"$@\" | true", "sh", g_program, g_project, "--only", other_char, "--work", (g_dir / "new-work").string(), "--json", (g_dir / "unread.json").string(), "--", "-DCASE=clean"}, {}, {}, {}, 0});
        EXPECT(fs::exists(g_dir / "unread.json"));
        // someone else's folder is left alone
        fs::path theirs = g_dir / "theirs";
        fs::create_directories(theirs);
        std::ofstream(theirs / "notes.txt") << "keep me\n";
        Got g = check("clean", {"--work", theirs.string()});
        EXPECT_EQ(g.code, 2);
        EXPECT(g.text.find("not from rsotherbuild") != std::string::npos);
        EXPECT_EQ(rsob::read_file(theirs / "notes.txt"), "keep me\n");
    }},
    {"work_folder", [] {
        // a link in the work folder must not lead a delete or a write to someone else's files
        const fs::path theirs = g_dir / "theirs", work = g_dir / "work";
        auto put = [](const fs::path& p) { fs::create_directories(p.parent_path()); std::ofstream(p) << "keep me\n"; };
        for (const char* name : {"logs", ".rsotherbuild", ".gitignore", "heap-probe.c"}) {
            fs::remove_all(theirs);
            fs::remove_all(work);
            put(theirs / "notes.txt");
            put(work / ".rsotherbuild");
            fs::remove(work / name);
            const bool folder = std::string(name) == "logs";
            fs::create_symlink(folder ? theirs : theirs / "notes.txt", work / name);
            EXPECT_EQ(check("clean", {"--only", "dirty-heap"}).code, 2);
            EXPECT_EQ(rsob::read_file(theirs / "notes.txt"), "keep me\n");
        }
        // checking a copy that an earlier run has kept must not delete it
        fs::remove_all(work);
        put(work / ".rsotherbuild");
        const std::string original = g_project;
        const fs::path kept = work / other_char / "source/project";
        fs::create_directories(kept.parent_path());
        fs::copy(original, kept, fs::copy_options::recursive);
        for (const fs::path& p : {kept, kept.parent_path() / "." / "project" / ""}) {
            g_project = p.string();
            Got g = check("clean", only_char);
            EXPECT_EQ(g.code, 2);
            EXPECT(fs::exists(kept / "CMakeLists.txt"));
        }
        // nor may the project itself be the work folder
        fs::remove_all(work);
        fs::copy(original, work, fs::copy_options::recursive);
        put(work / ".rsotherbuild");
        put(work / "normal/mine.txt");
        g_project = work.string();
        EXPECT_EQ(check("clean", only_char).code, 2);
        EXPECT(fs::exists(work / "normal/mine.txt"));
        g_project = original;
        // CMake takes the part up to a semicolon for a path of its own, and deletes what it finds there
        put(g_dir / "notes");
        EXPECT_EQ(check("clean", {"--only", other_char, "--work", (g_dir / "notes;old").string()}).code, 2);
        EXPECT_EQ(rsob::read_file(g_dir / "notes"), "keep me\n");
        // and a backslash for a slash, which leads to another folder
        put(g_dir / "other/project/normal/CMakeCache.txt");
        fs::copy(original, g_dir / "other\\project", fs::copy_options::recursive);
        EXPECT_EQ(check("clean", {"--only", other_char, "--work", (g_dir / "other\\project/work").string()}).code, 2);
        EXPECT_EQ(check("clean", {"--only", other_char, "--work", (g_dir / "other\\project2").string()}).code, 2);
        EXPECT(!fs::exists(g_dir / "other/project2"));
        fs::copy(original, g_dir / "other/project", fs::copy_options::recursive);
        g_project = (g_dir / "other\\project").string();
        EXPECT_EQ(check("clean", only_char).code, 2);
        g_project = original;
        // a slash at the end changes nothing
        EXPECT_EQ(check("clean", {"--only", other_char, "--work", work.string() + "2/"}).code, 0);
        EXPECT(!fs::exists(work.string() + "2/normal"));
        // what a test has made read-only is still deleted, so that the next run starts afresh
        fs::remove_all(work);
        EXPECT_EQ(check("read_only", only_char).code, 0);
        EXPECT(!fs::exists(work / "normal"));
        EXPECT(!fs::exists(work / other_char));
    }},
    {"own_compiler", [] {
        Got g = check("own_compiler", {"--only", other_char, "--only", "other-compiler"});
        EXPECT_EQ(g.found(other_char), "sign:fails");
        EXPECT_EQ(g.status("other-compiler"), "same as normal");
        EXPECT(g.json["normal"]["compiler"].string.find("clang") != std::string::npos);
    }},
    {"links_in_source", [] {
        // links of the project must not lead out of the copies and back into the project
        const std::string original = g_project;
        const fs::path mine = g_dir / "project";
        fs::copy(original, mine, fs::copy_options::recursive);
        fs::create_directories(mine / "real");
        fs::create_directory_symlink(mine / "real", mine / "bin");
        fs::create_directories(g_dir / "beside");
        std::ofstream(g_dir / "beside/data.txt") << "x\n";
        fs::create_symlink("../beside/data.txt", mine / "outside.txt");
        g_project = mine.string();
        Got g = check("into_source", {"--only", other_char, "--only", "no-asserts"});
        EXPECT_EQ(g.found(other_char), "sign:fails");
        EXPECT_EQ(g.found("no-asserts"), "work_in_assert:fails");
        EXPECT(fs::exists(g_dir / "work" / other_char / "source/project/real/sign"));
        EXPECT_EQ(rsob::read_file(g_dir / "work" / other_char / "source/project/outside.txt"), "x\n");
        // the same by other routes: out of the project and back in, and over a second name of its folder
        fs::create_directory_symlink(mine, g_dir / "alias");
        for (const fs::path& route : {fs::path("../project/real"), g_dir / "alias/real"}) {
            fs::remove(mine / "bin");
            fs::remove_all(mine / "real");
            fs::create_directories(mine / "real");
            fs::create_directory_symlink(route, mine / "bin");
            g = check("into_source", {"--only", other_char});
            EXPECT_EQ(g.found(other_char), "sign:fails");
            EXPECT(fs::exists(g_dir / "work" / other_char / "source/project/real/sign"));
        }
        // a link that leads out of the project works too if the project itself is named over a link
        fs::create_directories(g_dir / "elsewhere");
        fs::create_directory_symlink(mine, g_dir / "elsewhere/link");
        g_project = (g_dir / "elsewhere/link").string();
        g = check("into_source", {"--only", other_char});
        EXPECT_EQ(rsob::read_file(g_dir / "work" / other_char / "source/link/outside.txt"), "x\n");
        g_project = original;
    }},
    {"finished_library", [] {
        // it comes with the project, so no setting can change it
        const std::string original = g_project;
        const fs::path mine = g_dir / "project", library = mine / "library.so";
        fs::copy(original, mine, fs::copy_options::recursive);
        fs::copy_file(rsob::find_program("sh"), library);
        fs::last_write_time(library, fs::last_write_time(library) - std::chrono::hours(1));
        g_project = mine.string();
        Got g = check("into_source", {"--only", "reverse-init"});
        EXPECT_EQ(g.status("reverse-init"), "no difference");
        EXPECT(g.json["complete"].boolean);
        g_project = original;
    }},
    {"unreadable_folder", [] {
        const std::string original = g_project;
        const fs::path mine = g_dir / "project";
        fs::copy(original, mine, fs::copy_options::recursive);
        fs::create_directories(mine / "private/data");
        fs::permissions(mine / "private", fs::perms::none);
        const bool everything_is_readable = access((mine / "private/data").c_str(), F_OK) == 0;  // for root
        g_project = mine.string();
        Got g = check("into_source", only_char);
        EXPECT(everything_is_readable || (g.code == 2 && g.text.find("Could not copy " + (mine / "private").string()) != std::string::npos));
        // a copy that fails later costs one setting and not the run
        fs::permissions(mine / "private", fs::perms::owner_all);
        fs::remove_all(mine / "private");
        setenv("RSOB_ORIGINAL", mine.c_str(), 1);
        g = check("locks_the_original", only_char);
        EXPECT(everything_is_readable || g.status(other_char) == "did not configure");
        EXPECT(everything_is_readable || g.setting(other_char)["error"].string.find("Could not copy ") == 0);
        g_project = original;
    }},
    {"link_as_build_folder", [] {
        // it leads nowhere yet, and the builds must not be done behind it
        const std::string original = g_project;
        const fs::path mine = g_dir / "project";
        fs::copy(original, mine, fs::copy_options::recursive);
        fs::create_directory_symlink(g_dir / "nowhere", mine / "build");
        g_project = mine.string();
        Got g = check("reads_from_above", only_char);
        EXPECT_EQ(g.found(other_char), "sign_above:fails");
        EXPECT(!fs::exists(g_dir / "nowhere"));
        g_project = original;
    }},
    {"folders_for_cmake", [] {
        // the tool chooses the folders, or it would build in one of the user's
        const fs::path theirs = g_dir / "theirs";
        fs::create_directories(theirs);
        std::ofstream(theirs / "CMakeCache.txt") << "keep me\n";
        for (const std::vector<std::string>& extra : std::vector<std::vector<std::string>>{{"-B", theirs.string()}, {"-B" + theirs.string()}, {theirs.string()}, {"-S", g_project}, {"-H" + g_project}}) {
            Got g = check("clean", only_char, extra);
            EXPECT_EQ(g.code, 2);
            EXPECT(g.text.find(extra[0]) != std::string::npos);
            EXPECT_EQ(rsob::read_file(theirs / "CMakeCache.txt"), "keep me\n");
            EXPECT(!fs::exists(theirs / "CMakeFiles"));
        }
        // a value may be an argument of its own
        EXPECT_EQ(check("clean", only_char, {"-D", "CMAKE_BUILD_TYPE=Debug"}).code, 0);
        Got g = check("clean", {"--only", "no-asserts"}, {"-D", "CMAKE_CXX_FLAGS=-UNDEBUG"});
        EXPECT_EQ(g.status("no-asserts"), "not applied");
        // the build has to be driven the way its generator wants it
        g = check("clean", only_char, {"-G", "Unix Makefiles"});
        EXPECT(g.json["complete"].boolean);
        EXPECT_EQ(check("clean", only_char, {"-GNinja Multi-Config"}).code, 2);
    }},
    {"folder_in_an_argument", [] {
        // the project's folder is replaced by the copy, but not where another path only contains its name
        const std::string original = g_project;
        const fs::path mine = g_dir / "project", longer = fs::path(g_dir.string() + "/beside" + mine.string());
        fs::copy(original, mine, fs::copy_options::recursive);
        fs::create_directories(longer);
        std::ofstream(longer / "data.txt") << "x\n";
        std::ofstream(mine / "data.txt") << "x\n";
        g_project = mine.string();
        // no test passes at first because of the read from "..", so there are copies
        for (const fs::path& named : {longer, mine}) {
            Got g = check("reads_from_above", {"--only", other_char, "--keep"}, {"-DNAMED=" + named.string()});
            EXPECT_EQ(g.found(other_char), "sign_above:fails");
            const std::string cache = rsob::read_file(g_dir / "work" / other_char / "source/project/build/CMakeCache.txt");
            EXPECT(cache.find("NAMED:UNINITIALIZED=" + (named == mine ? g_dir / "work" / other_char / "source/project" : longer).string() + "\n") != std::string::npos);
        }
        g_project = original;
    }},
    {"folder_behind_a_link", [] {
        // "link/.." is the folder above the one that the link leads to
        const std::string original = g_project;
        fs::create_directories(g_dir / "a/b");
        fs::copy(original, g_dir / "a/project", fs::copy_options::recursive);
        fs::create_directory_symlink(g_dir / "a/b", g_dir / "link");
        fs::create_directories(g_dir / "project");
        std::ofstream(g_dir / "project/CMakeLists.txt") << "message(FATAL_ERROR \"another project\")\n";
        g_project = (g_dir / "link/../project").string();
        EXPECT_EQ(check("clean", only_char).code, 0);
        g_project = original;
    }},
    {"ignored_signals", [] {
        // under nohup the run goes on when the terminal closes, and a parent that ignores its children hides no failed build
        const fs::path work = g_dir / "work";
        std::thread run([&] { rsob::run({{"sh", "-c", "trap '' HUP CHLD; echo $$ > \"$0\"; exec \"$@\"", (g_dir / "pid").string(), g_program, g_project, "--only", other_char, "--work", work.string(), "--", "-DCASE=never_builds"}, {{"CXX", "g++"}, {"CC", "gcc"}}, {}, g_dir / "log.txt", 0}); });
        while (!fs::exists(work / "normal")) std::this_thread::sleep_for(std::chrono::milliseconds(20));
        kill(std::stoi(rsob::read_file(g_dir / "pid")), SIGHUP);
        run.join();
        EXPECT(rsob::read_file(g_dir / "log.txt").find("The normal build had errors") != std::string::npos);
    }},
    {"nothing_runs_on", [] {
        // Ninja starts every step in a process group of its own
        auto runs = [] {
            const std::string pid = rsob::trim(rsob::read_file(g_dir / "work/normal/build/pid"));
            EXPECT(!pid.empty());
            return !rsob::read_file("/proc/" + pid + "/cmdline").empty();
        };
        check("endless_step", {"--only", other_char, "--build-timeout", "3", "--keep"});
        EXPECT(!runs());
        for (const int sig : {SIGTERM, SIGQUIT}) {
            fs::remove_all(g_dir / "work");
            fs::remove(g_dir / "pid");
            std::thread stopped([&] { rsob::run({{"sh", "-c", "echo $$ > \"$0\"; exec \"$@\"", (g_dir / "pid").string(), g_program, g_project, "--only", other_char, "--work", (g_dir / "work").string(), "--", "-DCASE=endless_step"}, {{"CXX", "g++"}, {"CC", "gcc"}}, {}, g_dir / "log.txt", 60}); });
            while (rsob::read_file(g_dir / "work/normal/build/pid").empty()) std::this_thread::sleep_for(std::chrono::milliseconds(20));
            kill(std::stoi(rsob::read_file(g_dir / "pid")), sig);
            stopped.join();
            EXPECT(!runs());
        }
    }},
    {"two_at_once", [] {
        // the second run would delete the builds of the first
        const std::string work = (g_dir / "work").string();
        std::thread first([&] { rsob::run({{g_program, g_project, "--work", work, "--only", other_char, "--json", (g_dir / "first.json").string(), "--", "-DCASE=slow_configure"}, {{"CXX", "g++"}, {"CC", "gcc"}}, {}, g_dir / "first.txt", 0}); });
        while (!fs::exists(g_dir / "work/normal/build/started")) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        Got g = check("clean", only_char);
        EXPECT_EQ(g.code, 2);
        EXPECT(g.text.find("in use") != std::string::npos);
        first.join();
        EXPECT(rsob::read_file(g_dir / "first.json").find("\"findings\": 0") != std::string::npos);
        // and it is free again afterwards
        EXPECT_EQ(check("clean", only_char).code, 0);
    }},
    {"other_language", [] {
        setenv("LANGUAGE", "tr", 1);
        EXPECT_EQ(check("speaks_english", only_char).code, 0);
    }},
    {"program_in_current_folder", [] {
        // with "." or an empty entry in PATH, a file of the project could stand in for cmake or a compiler
        const fs::path here = g_dir / "here";
        fs::create_directories(here);
        for (const char* name : {"cmake", "ctest", "g++", "gcc", "ninja", "clang++", "ld.lld"}) {
            std::ofstream(here / name) << "#!/bin/sh\ntouch \"" << (g_dir / "ran").string() << "\"\nexit 1\n";
            fs::permissions(here / name, fs::perms::owner_all);
        }
        const std::string path = std::getenv("PATH");
        for (const std::string& p : {".:" + path, ":" + path, "./:" + path}) {
            fs::path json = g_dir / "r.json";
            fs::remove(json);
            int code = rsob::run({{g_program, g_project, "--only", other_char, "--only", "other-compiler", "--work", (g_dir / "work").string(), "--json", json.string(), "--", "-DCASE=clean"}, {{"PATH", p}, {"CXX", "g++"}, {"CC", "gcc"}}, here, g_dir / "log.txt", 0}).code;
            EXPECT_EQ(code, 0);
            EXPECT(!fs::exists(g_dir / "ran"));
        }
    }},
    {"markdown", [] {
        const fs::path md = g_dir / "summary.md", source = g_dir / "main.cpp", link = g_dir / "link.md", work = g_dir / "md-work";
        auto write = [](const fs::path& to, const std::string& text) { std::ofstream(to, std::ios::trunc) << text; };
        // the summary of a job on GitHub is known by the variable that names it, and may hold text of other steps
        auto start = [&](const fs::path& to, const std::string& job = {}, std::vector<std::string> more = {}) {
            std::vector<std::string> c = {g_program, g_project, "--work", work.string(), "--only", other_char, "--markdown", to.string()};
            c.insert(c.end(), more.begin(), more.end());
            c.insert(c.end(), {"--", "-DCASE=names"});
            return rsob::run({c, {{"CXX", "g++"}, {"CC", "gcc"}, {"GITHUB_STEP_SUMMARY", job}}, {}, g_dir / "output.txt", 0}).code;
        };
        write(source, "int main() {}\n");
        for (const std::string& job : {std::string(), md.string()}) {
            EXPECT_EQ(start(source, job), 2);
            EXPECT_EQ(rsob::read_file(source), "int main() {}\n");
            EXPECT(!fs::exists(work));  // it says so before anything is built
        }
        fs::create_symlink(source, link);
        EXPECT_EQ(start(link), 2);
        EXPECT_EQ(start(g_dir), 2);
        EXPECT_EQ(start(g_dir / "no-such-folder/summary.md"), 2);
        EXPECT(!fs::exists(work));
        EXPECT_EQ(rsob::read_file(source), "int main() {}\n");

        write(md, "before\n");
        EXPECT_EQ(start(md, md.string()), 1);
        std::string s = rsob::read_file(md);
        EXPECT(s.rfind("before\n", 0) == 0);
        EXPECT(s.find("| `" + other_char + "` | 2 tests fail only here |") != std::string::npos);
        EXPECT(s.find("### a.b \\[x\\](1)+ $5 c\\|d fails with `" + other_char + "`") != std::string::npos);
        // without that variable a new file, and a second summary behind the first
        fs::remove(md);
        EXPECT_EQ(start(md), 1);
        const std::string once = rsob::read_file(md);
        EXPECT_EQ(start(md), 1);
        s = rsob::read_file(md);
        EXPECT(s.rfind(once, 0) == 0 && s.size() > once.size() + 100);
        // one file can't be both
        fs::remove(md);
        EXPECT_EQ(start(md, {}, {"--json", (g_dir / "./summary.md").string()}), 2);
        EXPECT(!fs::exists(md));
        EXPECT_EQ(start("/dev/null"), 1);

        rsob::Report r;
        r.error = "a &lt; b ~c~";
        EXPECT(rsob::markdown_report(r).find("a \\&lt; b \\~c\\~") != std::string::npos);
    }},
};

int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "--names") {
        for (const auto& [name, f] : cases) std::cout << name << "\n";
        return 0;
    }
    if (argc != 5) return 2;
    g_program = argv[1];
    g_project = argv[2];
    g_dir = fs::path(argv[3]) / argv[4];
    if (fs::exists(g_dir)) rsob::run({{"chmod", "-R", "u+rwx", g_dir.string()}, {}, {}, {}, 0});  // some tests lock folders
    fs::remove_all(g_dir);
    fs::create_directories(g_dir);
    try {
        cases.at(argv[4])();
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
    return failures != 0;
}

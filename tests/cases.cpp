// Runs the finished program on the small projects in tests/project and reads its JSON.
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <stdexcept>

#include "expect.h"
#include "json.h"
#include "process.h"
#include "text.h"

namespace fs = std::filesystem;
using rsob::Json;

static std::string g_program, g_project;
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

static const std::vector<std::string> only_char = {"--only", "unsigned-char"};

static const std::map<std::string, std::function<void()>> cases = {
    {"planted", [] {
        Got g = check("planted");
        EXPECT_EQ(g.code, 1);
        EXPECT_EQ(g.found("dirty-heap"), "heap:fails");
        EXPECT_EQ(g.found("unsigned-char"), "sign:fails");
        EXPECT_EQ(g.found("stack-pattern"), "stack:fails");
        EXPECT_EQ(g.found("fused-math"), "fused:fails");
        EXPECT(g.setting("fused-math")["note"].string.find("fusing is the cause") != std::string::npos);
        // Clang also sets this global up at compile time, so it may or may not differ
        EXPECT(g.found("other-compiler").find("order:fails") != std::string::npos);
        EXPECT_EQ(g.found("reverse-init"), "globals:fails");
        EXPECT(g.text.find("GLIBC_TUNABLES=glibc.malloc.perturb=165 ctest") != std::string::npos);
        // what the report tells the reader to run has to exist
        for (const char* kept : {"normal", "unsigned-char", "reverse-init"}) EXPECT(fs::exists(g_dir / "work" / kept / "CTestTestfile.cmake"));
    }},
    {"clean", [] {
        Got g = check("clean", {"--strict"});
        EXPECT_EQ(g.code, 0);
        EXPECT(g.json["complete"].boolean);
        for (const Json& s : g.json["settings"].array) EXPECT_EQ(s["status"].string, "no difference");
        EXPECT_EQ(g.json["settings"].array.size(), 6u);
        EXPECT(!fs::exists(g_dir / "work" / "normal"));
    }},
    {"not_applied", [] {
        Got g = check("pinned", {"--only", "unsigned-char", "--only", "stack-pattern", "--only", "fused-math"});
        EXPECT_EQ(g.code, 0);
        for (const char* s : {"unsigned-char", "stack-pattern", "fused-math"}) EXPECT_EQ(g.status(s), "not applied");
        EXPECT(g.setting("unsigned-char")["note"].string.find("-fsigned-char") != std::string::npos);
        EXPECT(g.setting("fused-math")["note"].string.find("-ffp-contract=off") != std::string::npos);
        EXPECT(!g.json["complete"].boolean);
        EXPECT(g.text.find("Not everything was checked") != std::string::npos);
        EXPECT_EQ(check("pinned", {"--only", "unsigned-char", "--strict"}).code, 3);
    }},
    {"partly_applied", [] {
        Got g = check("pinned_half", only_char);
        EXPECT_EQ(g.found("unsigned-char"), "sign:fails");
        EXPECT_EQ(g.setting("unsigned-char")["files_applied"].number, 1.0);
        EXPECT_EQ(g.setting("unsigned-char")["files"].number, 2.0);
        EXPECT(g.text.find("applied to 1 of 2 source files") != std::string::npos);
        EXPECT(!g.json["complete"].boolean);
    }},
    {"second_route", [] {
        // CMAKE_CXX_FLAGS is overwritten, the per-configuration variable still works
        EXPECT_EQ(check("overwritten", only_char).found("unsigned-char"), "sign:fails");
        EXPECT_EQ(check("overwritten", only_char, {"-DCMAKE_BUILD_TYPE=Debug"}).found("unsigned-char"), "sign:fails");
        EXPECT_EQ(check("overwritten_all", only_char).status("unsigned-char"), "not applied");
    }},
    {"same_as_normal", [] {
        Got g = check("already", only_char);
        EXPECT_EQ(g.code, 0);
        EXPECT_EQ(g.status("unsigned-char"), "same as normal");
    }},
    {"hang", [] {
        Got g = check("hang", {"--only", "unsigned-char", "--test-timeout", "3"});
        EXPECT_EQ(g.code, 1);
        EXPECT_EQ(g.found("unsigned-char"), "eof:hangs");
        EXPECT_EQ(g.setting("unsigned-char")["findings"].array.at(0)["changed_failed"].number, 3.0);
    }},
    {"too_slow", [] {
        Got g = check("slow", {"--only", "unsigned-char", "--test-timeout", "3"});
        EXPECT_EQ(g.code, 0);
        EXPECT_EQ(g.found("unsigned-char"), "");
        EXPECT_EQ(g.found("unsigned-char", "not_counted"), "slow:too slow");
        EXPECT_EQ(g.status("unsigned-char"), "partly checked");
    }},
    {"unsteady", [] {
        Got g = check("unsteady", only_char);
        EXPECT_EQ(g.code, 0);
        EXPECT_EQ(g.found("unsigned-char"), "");
        EXPECT_EQ(g.found("unsigned-char", "not_counted"), "now_and_then:unsteady");
        g = check("unsteady_normal", only_char);
        EXPECT_EQ(g.code, 0);
        EXPECT_EQ(g.json["normal"]["unsteady"].array.at(0).string, "every_other_run");
        EXPECT_EQ(g.setting("unsigned-char")["tests_expected"].number, 1.0);
        EXPECT(g.text.find("unsteady, left out: every_other_run") != std::string::npos);
    }},
    {"build_fails", [] {
        Got g = check("nobuild", only_char);
        EXPECT_EQ(g.code, 0);
        EXPECT_EQ(g.status("unsigned-char"), "partly checked");
        EXPECT_EQ(g.setting("unsigned-char")["tests_run"].number, 1.0);
        EXPECT(!g.setting("unsigned-char")["built_fully"].boolean);
        EXPECT(g.text.find("some files did not build") != std::string::npos);
        EXPECT(g.setting("unsigned-char")["error"].string.find("char has to be signed") != std::string::npos);
        g = check("noconfigure", only_char);
        EXPECT_EQ(g.code, 0);
        EXPECT_EQ(g.status("unsigned-char"), "did not configure");
        EXPECT(g.setting("unsigned-char")["error"].string.find("char has to be signed") != std::string::npos);
    }},
    {"cpu_flags_to_blame", [] {
        Got g = check("wide", {"--only", "fused-math"});
        EXPECT_EQ(g.found("fused-math"), "wide:fails");
        EXPECT(g.setting("fused-math")["note"].string.find("-march=x86-64-v3 and not fusing") != std::string::npos);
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
        EXPECT_EQ(g.status("unsigned-char"), "no difference");
        EXPECT(g.json["normal"]["build_error"].string.find("syntax_error.cpp") != std::string::npos);
        EXPECT(!g.json["complete"].boolean);
        g = check("no such case", only_char);
        EXPECT_EQ(g.code, 2);
        EXPECT(g.text.find("does not configure") != std::string::npos);
    }},
    {"odd_test_names", [] {
        Got g = check("names", only_char);
        EXPECT_EQ(g.found("unsigned-char"), "a.b [x](1)+:fails a.b [x](1)+ $5 c|d:fails");
    }},
    {"asserts_stay_on", [] { EXPECT_EQ(check("asserts", only_char).found("unsigned-char"), "asserts:fails"); }},
    {"repeat_limit", [] {
        Got g = check("many", {"--only", "unsigned-char", "--max-repeat", "2"});
        EXPECT_EQ(g.found("unsigned-char"), "sign1:fails sign2:fails");
        EXPECT_EQ(g.setting("unsigned-char")["not_repeated"].array.size(), 3u);
    }},
    {"own_flags_are_kept", [] {
        // the flags the user passes stay next to ours
        Got g = check("planted", only_char, {"-DCMAKE_CXX_FLAGS=-DMINE=1"});
        std::string all;
        for (const Json& a : g.setting("unsigned-char")["configure"].array) all += a.string + "\n";
        EXPECT(all.find("-DCMAKE_CXX_FLAGS=-DMINE=1 -funsigned-char\n") != std::string::npos);
    }},
    {"missing_compiler", [] {
        Got g = check("clean", {"--only", "other-compiler", "--other-cxx", "/no/such/compiler"});
        EXPECT_EQ(g.code, 0);
        EXPECT_EQ(g.status("other-compiler"), "not available");
        EXPECT(!g.json["complete"].boolean);
    }},
    {"command_line", [] {
        EXPECT_EQ(check("clean", {"--only", "no-such-setting"}).code, 2);
        EXPECT_EQ(check("clean", {"--jobs", "0"}).code, 2);
        EXPECT_EQ(check("clean", {"-jx"}).code, 2);
        EXPECT_EQ(check("clean", {"--bogus"}).code, 2);
        EXPECT_EQ(check("clean", {"-j2", "--only=unsigned-char"}).code, 0);
        // someone else's folder is left alone
        fs::path theirs = g_dir / "theirs";
        fs::create_directories(theirs);
        std::ofstream(theirs / "notes.txt") << "keep me\n";
        Got g = check("clean", {"--work", theirs.string()});
        EXPECT_EQ(g.code, 2);
        EXPECT(g.text.find("not from rsotherbuild") != std::string::npos);
        EXPECT_EQ(rsob::read_file(theirs / "notes.txt"), "keep me\n");
    }},
    {"markdown", [] {
        fs::path md = g_dir / "summary.md";
        std::ofstream(md) << "before\n";
        check("names", {"--only", "unsigned-char", "--markdown", md.string()});
        std::string s = rsob::read_file(md);
        EXPECT(s.rfind("before\n", 0) == 0);
        EXPECT(s.find("| `unsigned-char` | 2 tests fail only here |") != std::string::npos);
        EXPECT(s.find("### a.b \\[x\\](1)+ $5 c\\|d fails with `unsigned-char`") != std::string::npos);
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

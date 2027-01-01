#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <random>
#include <stdexcept>

#include "compile_db.h"
#include "expect.h"
#include "json.h"
#include "junit.h"
#include "locate.h"
#include "text.h"
#include "tree.h"
#include "verdict.h"

using namespace rsob;

static void text() {
    EXPECT_EQ(join(shell_split(R"(g++ -DX=\"a\ b\" 'c d' "e\"f" -o x.o)"), "|"), R"(g++|-DX="a b"|c d|e"f|-o|x.o)");
    EXPECT_EQ(shell_split("  ").size(), 0u);
    EXPECT_EQ(shell_split("a ''").size(), 2u);
    EXPECT_EQ(shell_quote("it's"), "'it'\\''s'");
    EXPECT_EQ(shell_quote("-DA=b"), "-DA=b");
    EXPECT_EQ(cmake_regex_escape("a.b[1](x)+"), "a\\.b\\[1\\]\\(x\\)\\+");
    EXPECT_EQ(printable("a\x1b[31mb\xff\xc3\xa7\xed\xa0\x80"), "a[31mb?\xc3\xa7???");
}

static void json() {
    Json j = Json::parse(R"({"a": [1, -2.5e1, true, null], "b": {"c": "x\"\u00e7\ud83d\ude00\n"}})");
    EXPECT_EQ(j["a"].array.size(), 4u);
    EXPECT_EQ(j["a"].array[1].number, -25.0);
    EXPECT_EQ(j["b"]["c"].string, "x\"\xc3\xa7\xf0\x9f\x98\x80\n");
    EXPECT(j["missing"]["deeper"].type == Json::Type::null);
    EXPECT_THROWS(Json::parse("{\"a\": "));
    EXPECT_THROWS(Json::parse("[1] x"));
    EXPECT_EQ(Json::parse(json_quote("tab\t\"q\"\\ \xff")).string, "tab\t\"q\"\\ ?");
}

static void junit() {
    auto r = parse_junit(R"(<?xml version="1.0"?><testsuite name="x &gt; y" tests="4">
<testcase name="a &lt;1&gt;" classname="a" time="0.25" status="run"><properties/><system-out>one &amp; two</system-out></testcase>
<testcase name="b" time="1" status="fail"><failure message=""/><system-out><![CDATA[x < y]]></system-out></testcase>
<testcase name="c" time="5" status="fail"><failure message="Timeout"/></testcase>
<testcase name="d" time="0" status="notrun"><skipped message="SKIP_RETURN_CODE=77"/></testcase></testsuite>)");
    EXPECT_EQ(r.size(), 4u);
    EXPECT_EQ(r[0].name, "a <1>");
    EXPECT_EQ(r[0].output, "one & two");
    EXPECT_EQ(r[0].seconds, 0.25);
    EXPECT(r[0].outcome == Outcome::passed);
    EXPECT(r[1].outcome == Outcome::failed);
    EXPECT_EQ(r[1].output, "x < y");
    EXPECT(r[2].outcome == Outcome::timed_out);
    EXPECT(r[3].outcome == Outcome::not_run);
    EXPECT_THROWS(parse_junit("<testsuite><testcase name=\"a\" status=\"run\"/>"));
}

static TestResult t(Outcome o, double s = 0.1) { return {"t", o, s, "", ""}; }

static void verdicts() {
    using O = Outcome;
    std::vector<TestResult> good(3, t(O::passed));
    EXPECT(judge(good, {3, t(O::failed)}) == Kind::failure);
    EXPECT(judge(good, {t(O::failed), t(O::passed), t(O::failed)}) == Kind::unsteady);
    EXPECT(judge({t(O::passed), t(O::failed), t(O::passed)}, {3, t(O::failed)}) == Kind::unsteady);
    EXPECT(judge(good, {t(O::failed), t(O::not_run), t(O::failed)}) == Kind::unsteady);
    EXPECT(judge(good, {}) == Kind::unsteady);
    EXPECT(judge(good, {3, t(O::timed_out, 30)}) == Kind::hang);
    EXPECT(judge({3, t(O::passed, 3)}, {3, t(O::timed_out, 30)}) == Kind::hang);
    EXPECT(judge({3, t(O::passed, 3.1)}, {3, t(O::timed_out, 30)}) == Kind::too_slow);
    EXPECT(judge(good, {t(O::timed_out, 30), t(O::failed), t(O::failed)}) == Kind::failure);
    EXPECT(judge({3, t(O::passed, 9)}, {t(O::timed_out, 30), t(O::failed), t(O::failed)}) == Kind::too_slow);
    EXPECT_EQ(limit_for(0.1, 120), 30.0);
    EXPECT_EQ(limit_for(4, 120), 80.0);
    EXPECT_EQ(limit_for(50, 120), 120.0);
    EXPECT_EQ(limit_for(0.1, 5), 5.0);
}

static void baseline() {
    using O = Outcome;
    auto named = [](const char* n, O o) { return TestResult{n, o, 1, "", ""}; };
    Baseline b = split_baseline({named("good", O::passed), named("bad", O::failed), named("flaky", O::passed), named("skip", O::not_run), named("gone", O::passed), named("twin", O::passed), named("twin", O::failed)},
                                {named("good", O::passed), named("bad", O::timed_out), named("flaky", O::failed), named("skip", O::not_run), named("twin", O::passed), named("twin", O::failed)});
    EXPECT_EQ(b.steady.size(), 1u);
    EXPECT_EQ(b.steady[0].name, "good");
    EXPECT_EQ(join(b.failing, ","), "bad,twin");
    EXPECT_EQ(join(b.unsteady, ","), "flaky,gone");
    EXPECT_EQ(join(b.not_run, ","), "skip");
    b.steady.push_back(named("lost", O::passed));
    b.steady.push_back(named("off", O::passed));
    std::vector<std::string> unchecked;
    auto d = differences(b, {named("good", O::failed), named("bad", O::failed), named("off", O::not_run)}, unchecked);
    EXPECT_EQ(d.size(), 1u);
    EXPECT_EQ(join(unchecked, ","), "lost,off");
}

static std::vector<CompileCommand> db(const std::string& flags, const std::string& file = "/p/a.cpp", const std::string& cxx = "/usr/bin/g++") {
    return {{file, "a.o", shell_split(cxx + " " + flags + " -o a.o -c " + file)}};
}

static Reach reach(SettingId id, const std::string& before, const std::string& after, const std::string& file = "/p/a.cpp", Arch arch = Arch::x86_64) {
    // stands in for the compiler: on x86 v3 and native have FMA here, nothing else does.
    // GCC's rules, except that -ffast-math turns fusing back on as in Clang
    auto probe = [arch](const std::string&, const std::vector<std::string>& flags, bool c_language) -> std::optional<bool> {
        bool cpu = arch == Arch::aarch64, fuse = true, optimised = true;
        for (const auto& f : flags)
            if (c_language && f.rfind("-std=c", 0) == 0) fuse = false;
        for (const auto& f : flags) {
            if (f.rfind("-march=", 0) == 0) cpu = f == "-march=x86-64-v3" || f == "-march=native";
            if (f.rfind("-ffp-contract=", 0) == 0) fuse = f == "-ffp-contract=fast";
            if (f == "-ffast-math") fuse = true;
            if (f == "-mbroken") return std::nullopt;
            if (f[1] == 'O') optimised = f != "-O0";
        }
        return cpu && fuse && optimised;
    };
    for (const Setting& s : all_settings(arch))
        if (const std::string compiler = file.ends_with(".c") ? "/usr/bin/gcc" : "/usr/bin/g++"; s.id == id)
            return measure_reach(s, db(before, file, compiler), db(after, file, compiler), "/usr/bin/clang", "/usr/bin/clang++", probe);
    throw std::runtime_error("no such setting");
}

static void reaches() {
    using S = SettingId;
    EXPECT_EQ(reach(S::char_sign, "", "-funsigned-char").applied, 1);
    Reach r = reach(S::char_sign, "-fsigned-char", "-funsigned-char -O2 -fsigned-char");
    EXPECT_EQ(r.applied, 0);
    EXPECT_EQ(r.blocker, "-fsigned-char");
    EXPECT_EQ(reach(S::char_sign, "-fsigned-char", "-fsigned-char -funsigned-char").applied, 1);
    EXPECT_EQ(reach(S::char_sign, "-funsigned-char", "-funsigned-char -funsigned-char").already, 1);
    EXPECT_EQ(reach(S::char_sign, "-Wall", "-Wall").missing, 1);
    EXPECT_EQ(reach(S::stack_pattern, "", "-ftrivial-auto-var-init=pattern -ftrivial-auto-var-init=zero").blocker, "-ftrivial-auto-var-init=zero");
    const std::string ours = "-march=x86-64-v3 -ffp-contract=fast ";
    EXPECT_EQ(reach(S::contraction, "", ours).applied, 1);
    EXPECT_EQ(reach(S::contraction, "-ffp-contract=off", ours + "-ffp-contract=off").blocker, "-ffp-contract=off");
    EXPECT_EQ(reach(S::contraction, "-march=x86-64-v2", ours + "-march=x86-64-v2").blocker, "-march=x86-64-v2");
    EXPECT_EQ(reach(S::contraction, "-march=native", ours + "-march=native").already, 1);
    EXPECT_EQ(reach(S::contraction, "-march=native -ffp-contract=off", ours + "-march=native").applied, 1);
    // strict C does not fuse unless told to
    EXPECT_EQ(reach(S::contraction, "-march=native -std=c11", ours + "-march=native -std=c11", "/p/a.c").applied, 1);
    EXPECT_EQ(reach(S::contraction, "-O2", ours + "-O2 -mbroken").applied, 0);
    EXPECT_EQ(reach(S::contraction, "", ours + "-ffp-contract=off -O3").blocker, "-ffp-contract=off");
    // the compiler only fuses when it optimises
    EXPECT_EQ(reach(S::contraction, "-O0", ours + "-O0 -std=c++11").blocker, "-O0");
    EXPECT_EQ(reach(S::contraction, "-O0", ours + "-O0 -ffp-contract=off").blocker, "-ffp-contract=off");
    // two flags that each switch it off, so taking one away changes nothing
    r = reach(S::contraction, "", ours + "-march=x86-64 -ffp-contract=off");
    EXPECT_EQ(r.blocker, "-ffp-contract=off");
    EXPECT_EQ(r.missing, 0);

    EXPECT_EQ(reach(S::no_asserts, "", "-DNDEBUG").applied, 1);
    EXPECT_EQ(reach(S::no_asserts, "-DNDEBUG", "-DNDEBUG -DNDEBUG").already, 1);
    EXPECT_EQ(reach(S::no_asserts, "", "-DNDEBUG -UNDEBUG").blocker, "-UNDEBUG");
    EXPECT_EQ(reach(S::no_asserts, "", "-DNDEBUG=1").applied, 1);
    EXPECT_EQ(reach(S::no_asserts, "", "-DNDEBUG_MORE").missing, 1);

    // on ARM the two settings go the other way
    constexpr Arch arm = Arch::aarch64;
    EXPECT_EQ(find_setting("unsigned-char", arm)->name, "signed-char");
    EXPECT_EQ(find_setting("fused-math", arm)->name, "split-math");
    EXPECT_EQ(find_setting("signed-char", Arch::x86_64)->name, "unsigned-char");
    EXPECT(!find_setting("", arm));
    EXPECT_EQ(reach(S::char_sign, "", "-fsigned-char", "/p/a.cpp", arm).applied, 1);
    EXPECT_EQ(reach(S::char_sign, "-fsigned-char", "-fsigned-char", "/p/a.cpp", arm).already, 1);
    EXPECT_EQ(reach(S::char_sign, "", "-fsigned-char -funsigned-char", "/p/a.cpp", arm).blocker, "-funsigned-char");
    EXPECT_EQ(reach(S::contraction, "", "-ffp-contract=off", "/p/a.cpp", arm).applied, 1);
    EXPECT_EQ(reach(S::contraction, "-std=c11", "-ffp-contract=off -std=c11", "/p/a.c", arm).already, 1);
    EXPECT_EQ(reach(S::contraction, "-ffast-math", "-ffp-contract=off -O2 -ffast-math", "/p/a.cpp", arm).blocker, "-ffast-math");
    EXPECT_EQ(reach(S::contraction, "", "-O2", "/p/a.cpp", arm).missing, 1);

    // the real thing, with the compiler of this machine
    const bool here = this_arch == Arch::aarch64;
    EXPECT(ask_compiler_to_fuse("g++", {"-O2"}, false) == std::optional<bool>(here));
    EXPECT(ask_compiler_to_fuse("g++", {"-O2", here ? "-mcpu=generic" : "-march=x86-64-v3"}, false) == std::optional<bool>(true));
    EXPECT(ask_compiler_to_fuse("g++", {"-O2", "-ffp-contract=off"}, false) == std::optional<bool>(false));
    EXPECT(!ask_compiler_to_fuse("g++", {"-mno-such-flag"}, false).has_value());

    Reach same = measure_reach(*find_setting("other-compiler"), db(""), db(""), "/usr/bin/clang", "/usr/bin/clang++", nullptr);
    EXPECT_EQ(same.applied, 0);
    EXPECT_EQ(same.blocker, "/usr/bin/g++");
    EXPECT_EQ(measure_reach(*find_setting("other-compiler"), db(""), db("", "/p/a.cpp", "/usr/bin/ccache /usr/bin/clang++"), "/usr/bin/clang", "/usr/bin/clang++", nullptr).applied, 1);
    // a project can have a .c file compiled as C++
    EXPECT_EQ(measure_reach(*find_setting("other-library"), db("", "/p/a.c", "g++"), db("-stdlib=libc++", "/p/a.c", "/usr/bin/clang++"), "clang", "clang++", nullptr).applied, 1);
    EXPECT_EQ(measure_reach(*find_setting("other-library"), db("", "/p/a.c", "gcc"), db("", "/p/a.c", "/usr/bin/clang"), "clang", "clang++", nullptr).files, 0);
    EXPECT_EQ(measure_heap(db("-fsanitize=undefined")).applied, 1);
    EXPECT_EQ(measure_heap(db("-fsanitize=undefined,address")).applied, 0);
    // every ending that CMake takes for C++ by itself
    for (const char* end : {".C", ".CPP", ".cp", ".c++", ".cc", ".cpp", ".cxx", ".mpp", ".cppm", ".ccm", ".cxxm", ".c++m", ".ixx"})
        EXPECT_EQ(parse_compile_db("[{\"directory\":\"/b\",\"command\":\"g++ -o a.o -c /p/a" + std::string(end) + "\",\"file\":\"/p/a" + end + "\"}]").size(), 1u);
    auto list = parse_compile_db(R"([{"directory":"/b","command":"g++ -DA=\\\"x\\\" -o a.o -c /p/a.cpp","file":"/p/a.cpp"},
        {"directory":"/b","arguments":["cc","-c","/p/b.c"],"file":"/p/b.c"},
        {"directory":"/b","command":"g++ -c /b/_deps/x/x.cc","file":"/b/_deps/x/x.cc"},
        {"directory":"/b","command":"nvcc -c /p/k.cu","file":"/p/k.cu"}])");
    EXPECT_EQ(list.size(), 2u);
    EXPECT_EQ(list[0].argv[1], "-DA=\"x\"");
    EXPECT_EQ(list[0].output, "a.o");
}

static void errors() {
    EXPECT_EQ(first_error("ok\n/p/a.cpp:3:1: error: nope\n/p/b.cpp:1:1: error: later\n"), "/p/a.cpp:3:1: error: nope");
    EXPECT_EQ(first_error("-- x\nCMake Error at CMakeLists.txt:4 (message):\n  too old\n\n"), "CMake Error at CMakeLists.txt:4 (message): too old");
    EXPECT_EQ(first_error("/usr/bin/ld: cannot find -lzz: No such file\nclang++: error: linker command failed with exit code 1\n"), "/usr/bin/ld: cannot find -lzz: No such file");
    EXPECT_EQ(first_error("clang++: error: linker command failed with exit code 1\n"), "clang++: error: linker command failed with exit code 1");
    EXPECT_EQ(first_error("collect2: error: ld returned 1 exit status\n/p/a.cpp:3:1: error: nope\n"), "/p/a.cpp:3:1: error: nope");
    EXPECT_EQ(first_error("[1/9] cc a.c\nninja: build stopped: multiple rules generate twice.txt.\n"), "ninja: build stopped: multiple rules generate twice.txt.");
    EXPECT_EQ(first_error("ninja: build stopped: subcommand failed.\n"), "");
    EXPECT_EQ(first_error("all fine"), "");
    EXPECT_EQ(without_colours("\x1b[31mFAILED: \x1b[0ma.o\n\x1b[01m\x1b[K/p/a.cpp:3:1:\x1b[m\x1b[K \x1b[01;31m\x1b[Kerror: \x1b[m\x1b[Knope\x1b"), "FAILED: a.o\n/p/a.cpp:3:1: error: nope\x1b");

    // no room to write, or a compiler that was killed or crashed, is not a mistake in the code
    EXPECT_EQ(not_about_the_code("/p/a.cpp:3:1: internal compiler error: Segmentation fault\n"), "/p/a.cpp:3:1: internal compiler error: Segmentation fault");
    EXPECT_EQ(not_about_the_code("/p/a.cpp:3:1: warning: hm\n/usr/bin/ld: final link failed: No space left on device\n"), "/usr/bin/ld: final link failed: No space left on device");
    EXPECT_EQ(not_about_the_code("g++: fatal error: Killed signal terminated program cc1plus\n"), "g++: fatal error: Killed signal terminated program cc1plus");
    EXPECT_EQ(not_about_the_code("/p/a.cpp:3:1: error: nope\n   12 |   throw \"No space left on device\";\n"), "");
}

// Copies projects with random links in them. A link has to lead to the same file in the copy or outside of the
// project, and never back into the project itself.
static void links() {
    namespace fs = std::filesystem;
    char name[] = "/tmp/rsotherbuild-XXXXXX";
    if (!mkdtemp(name)) return EXPECT(false);
    const fs::path top = fs::canonical(name), project = top / "above/project", copy = top / "copy";
    std::mt19937 random(1);
    auto pick = [&](const std::vector<std::string>& v) { return v[random() % v.size()]; };
    auto below = [](const fs::path& p, const fs::path& folder) { return std::mismatch(folder.begin(), folder.end(), p.begin(), p.end()).first == folder.end(); };
    int same = 0, outside = 0, wrong = 0;
    for (int round = 0; round < 1500; ++round) {
        for (const auto& e : fs::directory_iterator(top)) fs::remove_all(e.path());
        fs::create_directories(project / "a/b");
        fs::create_directories(top / "beside/a");
        for (const fs::path& f : {project / "f", project / "a/f", project / "a/b/f", top / "beside/f", top / "beside/a/f"}) std::ofstream(f) << "x";
        fs::create_directory_symlink(project, top / "alias");
        fs::create_directory_symlink(top / "above", top / "alias-above");
        std::vector<fs::path> made;
        for (int i = 0; i < 6; ++i) {
            fs::path link = fs::path(pick({"", "a", "a/b"})) / ("l" + std::to_string(i)), target = pick({"", "", project.string(), (top / "alias").string(), (top / "alias-above/project").string(), (top / "beside").string()});
            for (size_t n = 1 + random() % 5; n > 0; --n) target /= pick({"..", "..", "..", "a", "b", "f", "l0", "l1", "l2", "project", "above", "beside", "alias", "none"});
            fs::create_symlink(target, project / link);
            made.push_back(link);
        }
        copy_source(random() % 3 == 0 ? top / "alias" : project, copy, top / "work", {});
        for (const auto& link : made) {
            std::error_code gone, gone_too;
            const fs::path before = fs::canonical(project / link, gone), after = fs::weakly_canonical(copy / link, gone_too);
            if (!gone) {
                const bool inside = below(before, project);
                ++(inside ? same : outside);
                const fs::path wanted = !inside ? before : before == project ? copy : copy / before.lexically_relative(project);
                wrong += after != wanted;
            } else if (!gone_too) {
                wrong += below(after, project);
            }
        }
    }
    fs::remove_all(top);
    EXPECT_EQ(wrong, 0);
    EXPECT(same > 50 && outside > 50);
}

// Hides groups of parts that make a test fail and looks for them.
static void groups() {
    std::mt19937 random(1);
    auto holds = [](const Parts& all, const Parts& some) { return std::includes(all.begin(), all.end(), some.begin(), some.end()); };
    int most = 0;
    for (int round = 0; round < 3000; ++round) {
        const size_t n = 1 + random() % 300;
        Parts all, left;
        while (all.size() < n) all.insert(random() % 1000);
        left = all;
        std::set<Parts> hidden;
        for (size_t g = 1 + random() % 5; g > 0 && !left.empty(); --g) {
            Parts group;
            for (size_t k = 1 + (random() % 3 == 0 ? random() % 3 : 0); k > 0 && !left.empty(); --k) {
                auto it = std::next(left.begin(), static_cast<long>(random() % left.size()));
                group.insert(*it);
                left.erase(it);
            }
            hidden.insert(group);
        }
        int runs = 0;
        const Search s = find_groups(all, [&](const Parts& p, const Parts&) {
            ++runs;
            return std::any_of(hidden.begin(), hidden.end(), [&](const Parts& g) { return holds(p, g); }) ? Trial::fails : Trial::passes;
        }, 1);
        EXPECT(std::set<Parts>(s.groups.begin(), s.groups.end()) == hidden);
        most = std::max(most, runs);
    }
    EXPECT(most < 200);

    // whatever a test does, a file is only named if the test fails with it and passes with all the others
    int named = 0;
    for (int round = 0; round < 20000; ++round) {
        std::map<Parts, Trial> ends;
        Parts all;
        for (size_t i = 0; i < 1 + random() % 6; ++i) all.insert(i);
        auto end = [&](const Parts& p, const Parts&) {
            const auto pick = random() % 3;
            return ends.emplace(p, p.empty() ? Trial::passes : p == all ? Trial::fails : pick == 0 ? Trial::passes : pick == 1 ? Trial::fails : Trial::other).first->second;
        };
        const Search s = find_groups(all, end, 2);
        EXPECT(s.groups.empty() != s.why_not.empty());
        Parts rest = all;
        for (const Parts& g : s.groups) {
            EXPECT(ends.at(g) == Trial::fails);
            for (size_t p : g) rest.erase(p);
        }
        if (!s.groups.empty()) { ++named; EXPECT(ends.at(rest) == Trial::passes); }
    }
    EXPECT(named > 1000);

    // part 5 reads what parts 2, 7 and 8 leave behind, so the test fails with any of them, and not at all once it is cured
    const Parts ten = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
    const Run reads = [](const Parts& p, const Parts& cured) { return cured.count(5) == 0 && (p.count(2) || p.count(5) || p.count(7) || p.count(8)) ? Trial::fails : Trial::passes; };
    EXPECT(find_groups(ten, reads, 1, true).groups == std::vector<Parts>{{5}});
    EXPECT_EQ(find_groups(ten, [&](const Parts& p, const Parts&) { return reads(p, {}); }, 1, false).groups.size(), 4u);

    // a result that changes from run to run is no result
    int turn = 0;
    const Search s = find_groups({1, 2, 3}, [&](const Parts& p, const Parts&) { return p.empty() ? Trial::passes : p.size() == 3 || ++turn % 2 == 0 ? Trial::fails : Trial::passes; }, 3);
    EXPECT(s.groups.empty());
}

int main() {
    groups();
    text();
    json();
    junit();
    verdicts();
    baseline();
    reaches();
    errors();
    links();
    if (failures) std::cerr << failures << " checks failed\n";
    return failures != 0;
}

#include <stdexcept>

#include "compile_db.h"
#include "expect.h"
#include "json.h"
#include "junit.h"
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

static TestResult t(Outcome o, double s = 0.1) { return {"t", o, s, ""}; }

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
    auto named = [](const char* n, O o) { return TestResult{n, o, 1, ""}; };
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

static Reach reach(SettingId id, const std::string& before, const std::string& after, const std::string& file = "/p/a.cpp") {
    // stands in for the compiler: v3 and native have FMA here, nothing else does
    auto probe = [](const std::string&, const std::vector<std::string>& m) {
        bool on = false;
        for (const auto& f : m) {
            if (f.rfind("-march=", 0) == 0) on = f == "-march=x86-64-v3" || f == "-march=native";
            if (f == "-mfma") on = true;
            if (f == "-mno-fma") on = false;
        }
        return on;
    };
    return measure_reach(id, db(before, file), db(after, file), "/usr/bin/clang", "/usr/bin/clang++", probe);
}

static void reaches() {
    using S = SettingId;
    EXPECT_EQ(reach(S::unsigned_char, "", "-funsigned-char").applied, 1);
    Reach r = reach(S::unsigned_char, "-fsigned-char", "-funsigned-char -O2 -fsigned-char");
    EXPECT_EQ(r.applied, 0);
    EXPECT_EQ(r.blocker, "-fsigned-char");
    EXPECT_EQ(reach(S::unsigned_char, "-fsigned-char", "-fsigned-char -funsigned-char").applied, 1);
    EXPECT_EQ(reach(S::unsigned_char, "-funsigned-char", "-funsigned-char -funsigned-char").already, 1);
    EXPECT_EQ(reach(S::unsigned_char, "-Wall", "-Wall").missing, 1);
    EXPECT_EQ(reach(S::stack_pattern, "", "-ftrivial-auto-var-init=pattern -ftrivial-auto-var-init=zero").blocker, "-ftrivial-auto-var-init=zero");
    const std::string ours = "-march=x86-64-v3 -ffp-contract=fast ";
    EXPECT_EQ(reach(S::fused_math, "", ours).applied, 1);
    EXPECT_EQ(reach(S::fused_math, "-ffp-contract=off", ours + "-ffp-contract=off").blocker, "-ffp-contract=off");
    EXPECT_EQ(reach(S::fused_math, "-march=x86-64-v2", ours + "-march=x86-64-v2").blocker, "-march=x86-64-v2");
    EXPECT_EQ(reach(S::fused_math, "-march=native", ours + "-march=native").already, 1);
    EXPECT_EQ(reach(S::fused_math, "-march=native -ffp-contract=off", ours + "-march=native").applied, 1);
    // strict C does not fuse unless told to
    EXPECT_EQ(reach(S::fused_math, "-march=native -std=c11", ours + "-march=native -std=c11", "/p/a.c").applied, 1);
    Reach same = measure_reach(S::other_compiler, db(""), db(""), "/usr/bin/clang", "/usr/bin/clang++", nullptr);
    EXPECT_EQ(same.applied, 0);
    EXPECT_EQ(same.blocker, "/usr/bin/g++");
    EXPECT_EQ(measure_reach(S::other_compiler, db(""), db("", "/p/a.cpp", "/usr/bin/ccache /usr/bin/clang++"), "/usr/bin/clang", "/usr/bin/clang++", nullptr).applied, 1);
    EXPECT_EQ(measure_heap(db("-fsanitize=undefined")).applied, 1);
    EXPECT_EQ(measure_heap(db("-fsanitize=undefined,address")).applied, 0);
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
    EXPECT_EQ(first_error("all fine"), "");
}

int main() {
    text();
    json();
    junit();
    verdicts();
    baseline();
    reaches();
    errors();
    if (failures) std::cerr << failures << " checks failed\n";
    return failures != 0;
}

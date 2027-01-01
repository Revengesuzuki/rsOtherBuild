#include "report.h"

#include <algorithm>
#include <cstdio>

#include "json.h"
#include "text.h"

namespace rsob {
namespace {

std::string seconds(double s) {
    char b[32];
    std::snprintf(b, sizeof b, s < 10 ? "%.1f s" : "%.0f s", s);
    return b;
}

std::string count(size_t n, const std::string& one, const std::string& many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

const char* status_name(const SettingResult& s) {
    switch (s.status) {
        case Status::checked: return s.findings.empty() ? (s.complete() && s.doubtful.empty() ? "no difference" : "partly checked") : "found";
        case Status::not_applied: return "not applied";
        case Status::same_as_normal: return "same as normal";
        case Status::not_available: return "not available";
        case Status::not_configured: return "did not configure";
        case Status::not_built: return "did not build";
        case Status::not_compared: return "not compared";
    }
    return "";
}

const char* kind_name(Kind k) {
    switch (k) {
        case Kind::failure: return "fails";
        case Kind::hang: return "hangs";
        case Kind::too_slow: return "too slow";
        case Kind::unsteady: return "unsteady";
        case Kind::no_build: return "does not build";
        case Kind::killed: return "killed";
        case Kind::not_started: return "not started";
        case Kind::beyond_emulator: return "beyond the emulator";
        case Kind::with_sanitizer: return "built with a sanitizer";
        case Kind::not_emulated: return "not emulated";
        case Kind::missing_parts: return "missing parts";
        case Kind::two_libraries: return "linked to both libraries";
    }
    return "";
}

// One line that says what was checked and what was not.
std::string result_line(const SettingResult& s) {
    std::vector<std::string> p;
    switch (s.status) {
        case Status::checked: break;
        case Status::not_configured:
        case Status::not_compared:
        case Status::not_built: return std::string(status_name(s)) + (s.error.empty() ? "" : ": " + s.error);
        default: return std::string(status_name(s)) + ": " + s.note;
    }
    size_t fails = 0, hangs = 0, slow = 0, unsteady = 0, killed = 0, missing = 0, not_started = 0, both = 0, beyond = 0, checked = 0, not_emulated = 0;
    bool no_build = false;
    for (const auto& f : s.findings) {
        if (f.kind == Kind::no_build) no_build = true;
        else (f.kind == Kind::hang ? hangs : fails)++;
    }
    if (no_build) p.push_back("does not build only here: " + s.error);
    for (const auto& f : s.doubtful) (f.kind == Kind::too_slow ? slow : f.kind == Kind::killed ? killed : f.kind == Kind::missing_parts ? missing : f.kind == Kind::not_started ? not_started : f.kind == Kind::two_libraries ? both : f.kind == Kind::beyond_emulator ? beyond : f.kind == Kind::with_sanitizer ? checked : f.kind == Kind::not_emulated ? not_emulated : unsteady)++;
    if (fails) p.push_back(count(fails, "test fails", "tests fail") + " only here");
    if (hangs) p.push_back(count(hangs, "test hangs", "tests hang") + " only here");
    // with none left, the lines below say what became of them
    if (size_t same = static_cast<size_t>(s.ran) - s.doubtful.size() - s.not_repeated.size(); s.findings.empty() && same > 0) p.push_back("no difference in " + count(same, "test", "tests"));
    if (slow) p.push_back(count(slow, "slow test", "slow tests") + " ran out of time");
    if (unsteady) p.push_back(count(unsteady, "unsteady test", "unsteady tests"));
    if (killed) p.push_back(count(killed, "test was", "tests were") + " killed, by the system because memory ran out, or by rsotherbuild because it printed too much");
    if (not_started) p.push_back(count(not_started, "test", "tests") + " could not start, because a shared library was not found");
    if (missing) p.push_back(count(missing, "test fails", "tests fail") + " where parts of the build are missing");
    if (both) p.push_back(count(both, "test fails", "tests fail") + " whose program loads libstdc++ as well, over a finished library that was built with it");
    if (beyond) p.push_back(count(beyond, "test does", "tests do") + " not pass in the emulator for this kind of machine either");
    if (checked) p.push_back(count(checked, "test fails", "tests fail") + " whose program is built with -fsanitize=vptr, which goes wrong with the libraries of some cross compilers");
    if (not_emulated) p.push_back(count(not_emulated, "test fails and starts", "tests fail and start") + " other programs, which this system can't run for another machine without an entry for QEMU in binfmt_misc");
    if (!s.not_repeated.empty()) p.push_back(std::to_string(s.not_repeated.size()) + " more failed and were not repeated");
    if (!s.passes_only_here.empty()) p.push_back(count(s.passes_only_here.size(), "test that fails normally passes", "tests that fail normally pass") + " here");
    if (!s.passes_not_repeated.empty()) p.push_back(std::to_string(s.passes_not_repeated.size()) + " more passed only here and were not repeated");
    if (s.not_compared) p.push_back(count(static_cast<size_t>(s.not_compared), "test does", "tests do") + " not pass with Clang and libstdc++ and can't be compared" + (s.reference_error.empty() ? "" : ". Some files did not build there: " + s.reference_error));
    if (const int left = s.expected - s.ran - s.not_compared; left > 0) p.push_back(std::to_string(left) + " of " + std::to_string(s.expected) + " did not run");
    if (s.incomplete_build && !no_build) p.push_back("some files did not build: " + s.error);
    if (s.reach.applied < s.reach.files) {
        std::string unit = s.setting.id == SettingId::reverse_init ? " linked files" : " source files";
        std::string t = "applied to " + std::to_string(s.reach.applied) + " of " + std::to_string(s.reach.files) + unit;
        if (s.reach.already) t += ", " + std::to_string(s.reach.already) + " already did this";
        if (!s.reach.blocker.empty()) t += ", the project uses " + s.reach.blocker;
        p.push_back(t);
    }
    return join(p, "; ");
}

// A name can hold a line break, and the rest of it would look like a line of the report.
std::string one_line(std::string s) {
    std::replace(s.begin(), s.end(), '\n', ' ');
    return s;
}

std::string normal_line(const Report& r) {
    const Baseline& b = r.baseline;
    std::string s = "Normal build with " + r.compiler + ": " + count(b.steady.size(), "test passes", "tests pass") + " twice";
    if (!b.failing.empty()) s += ", " + count(b.failing.size(), "fails", "fail");
    if (!b.unsteady.empty()) s += ", " + count(b.unsteady.size(), "is unsteady", "are unsteady");
    if (!b.not_run.empty()) s += ", " + std::to_string(b.not_run.size()) + " did not run";
    return s + ".";
}

std::string in_source_line(const Report& r) {
    if (r.build_inside) return "No test passes in a build folder outside of the source folder, so each build has its own copy of the source folder and is done inside it.";
    if (!r.copied) return "The project could not be built in a copy of its folder, so it was built where it is.";
    if (r.wrote_into_source) return "The project changes " + r.in_source + " in its source folder. That happened once in your folder and could not be told before. After that, each build had its own copy of the folder.";
    return "The project puts " + r.in_source + " into its source folder, so each build has its own copy of that folder.";
}

std::string change(const SettingResult& s) {
    std::vector<std::string> p;
    if (!s.setting.flags.empty()) p.push_back("compiler flags " + join(s.setting.flags, " "));
    if (!s.setting.cxxflags.empty()) p.push_back("C++ compiler flags " + join(s.setting.cxxflags, " "));
    if (!s.setting.ldflags.empty()) p.push_back("linker flags " + join(s.setting.ldflags, " "));
    for (const auto& [k, v] : s.setting.env) p.push_back("environment " + k + "=" + v);
    if (!s.compiler.empty()) p.push_back("compiler " + s.compiler);
    return join(p, ", ");
}

std::string finding_detail(const Finding& f, const SettingResult& s) {
    const std::string& setting = s.setting.name;
    if (f.kind == Kind::no_build) return "normal build: no error\n" + setting + ": an error";
    std::string n = std::to_string(f.repeats);
    return (s.setting.id == SettingId::other_library ? "with libstdc++: passed " : "normal build: passed ") + std::to_string(f.normal_passed) + " of " + n + ", up to " + seconds(f.normal_seconds) + (f.passes_with_gaps ? ". It also passes without the files that are missing in the other build" : "") + "\n" +
           (f.emulator_seconds > 0 || f.emulator_passed > 0 ? "under QEMU on this kind of machine: passed " + std::to_string(f.emulator_passed) + " of " + n + ", up to " + seconds(f.emulator_seconds) + "\n" : "") + setting + ": " +
           (f.kind == Kind::hang || f.kind == Kind::too_slow ? "stopped after " + seconds(f.changed_seconds) + ", " : "failed ") + std::to_string(f.changed_failed) + " of " + n +
           (f.reason.empty() ? "" : " (" + f.reason + ")") +
           (f.also.empty() ? "" : "\nit fails with " + join(f.also, " and ") + " too, which may already be the whole reason");
}

// What the search for the source files came to. Empty if there was none.
std::string behind_line(const Behind& b) {
    if (!b.found()) return b.why_not.empty() ? "" : "source file behind it: not found, because " + one_line(b.why_not);
    std::vector<std::string> groups;
    size_t files = 0;
    for (const auto& g : b.groups) {
        groups.push_back(one_line(join(g, " + ")));
        files += g.size();
    }
    std::string out = files == 1 ? "source file behind it: " : "source files behind it: ";
    out += join(groups, ", ") + (files == 1 ? ", or a header that it includes" : ", or headers that they include");
    if (b.groups.size() > 1) out += ". Each is enough for the test to fail";
    else if (files > 1) out += ". It takes all of them";
    return out + " (" + count(b.files, "file", "files") + " searched)";
}

std::string indent(const std::string& text, const std::string& by) {
    std::string out;
    for (const auto& l : split_lines(text)) out += by + l + "\n";
    return out;
}

std::string summary(const Report& r) {
    size_t n = r.findings();
    std::string s = n == 0 ? "No test failed only under another setting." : count(n, "difference", "differences") + " found.";
    if (r.normal_incomplete) s += " The normal build had errors, so whatever depends on them was not checked.";
    if (!std::all_of(r.settings.begin(), r.settings.end(), [](const SettingResult& x) { return x.complete(); })) s += " Not everything was checked, see the list.";
    return s;
}

// Settings that --fast settled in one build.
std::string shared_build(const Report& r) {
    for (const auto& s : r.settings)
        if (!s.together.empty()) return "Tried in one build, because of --fast: " + join(s.together, ", ") + ".";
    return {};
}

std::string plain(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == '\n') { out += ' '; continue; }
        if (std::string("\\|<>*_`[]").find(c) != std::string::npos) out += '\\';
        out += c;
    }
    return out;
}

std::string strings(const std::vector<std::string>& v) {
    std::string out = "[";
    for (size_t i = 0; i < v.size(); ++i) out += (i ? ", " : "") + json_quote(v[i]);
    return out + "]";
}

std::string finding_json(const Finding& f) {
    char t[96];
    std::snprintf(t, sizeof t, "\"normal_seconds\": %.3f, \"changed_seconds\": %.3f", f.normal_seconds, f.changed_seconds);
    std::vector<std::string> behind;
    for (const auto& g : f.behind.groups) behind.push_back(strings(g));
    return "{\"test\": " + json_quote(f.test) + ", \"kind\": " + json_quote(kind_name(f.kind)) + ", \"repeats\": " + std::to_string(f.repeats) + ", \"normal_passed\": " + std::to_string(f.normal_passed) +
           ", \"changed_failed\": " + std::to_string(f.changed_failed) + ", " + t + ", \"emulator_passed\": " + std::to_string(f.emulator_passed) + ", \"also_with\": " + strings(f.also) + ", \"passes_with_the_same_gaps\": " + (f.passes_with_gaps ? "true" : "false") + ", \"reason\": " + json_quote(f.reason) + ", \"source_files\": [" + join(behind, ", ") + "], \"source_files_note\": " + json_quote(f.behind.why_not) + ", \"files_searched\": " + std::to_string(f.behind.files) + ", \"output\": " + json_quote(f.output) + ", \"command\": " + strings(f.command) + "}";
}

}  // namespace

std::string text_report(const Report& r) {
    // names of tests and the like come from the project and may hold control characters
    if (!r.error.empty()) return printable(r.error) + "\n";
    std::string out = normal_line(r) + "\n";
    for (const auto& t : r.baseline.unsteady) out += "  unsteady, left out: " + one_line(t) + "\n";
    if (r.normal_incomplete) out += "  it had build errors: " + r.normal_error + "\n";
    if (!r.copied || r.build_inside || !r.in_source.empty()) out += "  " + in_source_line(r) + "\n";
    if (r.not_built_tests > 0) out += "  " + not_built_hint(r.not_built_tests) + "\n";
    out += "\n";
    size_t w = 0;
    for (const auto& s : r.settings) w = std::max(w, s.setting.name.size());
    for (const auto& s : r.settings) out += "  " + s.setting.name + std::string(w - s.setting.name.size() + 2, ' ') + result_line(s) + "\n";
    if (std::string t = shared_build(r); !t.empty()) out += "\n" + t + "\n";
    for (const auto& s : r.settings) {
        for (const auto& f : s.findings) {
            out += "\n" + one_line(f.test) + " " + kind_name(f.kind) + " with " + s.setting.name + "\n" + indent(finding_detail(f, s), "  ");
            if (!f.output.empty()) out += std::string(f.kind == Kind::no_build ? "  the first error:\n" : "  end of its output:\n") + indent(f.output, "    ");
            if (std::string b = f.also.empty() ? behind_line(f.behind) : ""; !b.empty()) out += "  " + b + "\n";
            out += "  run it again: " + shell_join(f.command) + "\n";
        }
        if (!s.findings.empty()) {
            if (!s.note.empty()) out += "  " + s.setting.name + ": " + s.note + "\n";
            out += "  what was changed: " + change(s) + "\n";
        }
        for (const auto& f : s.doubtful) out += "\n" + one_line(f.test) + " is " + kind_name(f.kind) + " with " + s.setting.name + ", not counted\n" + indent(finding_detail(f, s), "  ");
        if (!s.passes_only_here.empty()) out += "\n" + one_line(join(s.passes_only_here, ", ")) + (s.passes_only_here.size() == 1 ? " fails in the normal build and passes with " : " fail in the normal build and pass with ") + s.setting.name + "\n  what was changed: " + change(s) + "\n";
        if (!s.not_repeated.empty()) out += "\n" + s.setting.name + ", failed once and not repeated: " + one_line(join(s.not_repeated, ", ")) + "\n";
    }
    return printable(out + "\n" + summary(r) + "\n");
}

std::string markdown_report(const Report& r) {
    std::string out = "## rsOtherBuild\n\n";
    if (!r.error.empty()) return printable(out + plain(r.error) + "\n");
    out += plain(summary(r)) + " " + plain(normal_line(r)) + (!r.copied || r.build_inside || !r.in_source.empty() ? " " + plain(in_source_line(r)) : "") + "\n\n| Setting | Result |\n|---|---|\n";
    for (const auto& s : r.settings) out += "| `" + s.setting.name + "` | " + plain(result_line(s)) + " |\n";
    if (std::string t = shared_build(r); !t.empty()) out += "\n" + plain(t) + "\n";
    for (const auto& s : r.settings)
        if (!s.passes_only_here.empty()) out += "\nThese fail in the normal build and pass with `" + s.setting.name + "`: " + plain(join(s.passes_only_here, ", ")) + "\n";
    for (const auto& s : r.settings)
        for (const auto& f : s.findings) {
            out += "\n### " + plain(f.test) + " " + kind_name(f.kind) + " with `" + s.setting.name + "`\n\n";
            for (const auto& l : split_lines(finding_detail(f, s))) out += "- " + plain(l) + "\n";
            if (std::string b = f.also.empty() ? behind_line(f.behind) : ""; !b.empty()) out += "- " + plain(b) + "\n";
            out += "- what was changed: " + plain(change(s)) + "\n";
            if (!s.note.empty()) out += "- " + plain(s.note) + "\n";
            if (!f.output.empty()) out += "\n" + indent(f.output, "    ");
        }
    return printable(out);
}

std::string json_report(const Report& r) {
    std::string out = "{\n  \"tool\": \"rsOtherBuild\",\n  \"version\": " + json_quote(RSOB_VERSION) + ",\n  \"source\": " + json_quote(r.source.string());
    if (!r.error.empty()) return out + ",\n  \"error\": " + json_quote(r.error) + "\n}\n";
    std::vector<std::string> steady;
    for (const auto& t : r.baseline.steady) steady.push_back(t.name);
    out += ",\n  \"complete\": " + std::string(r.complete() ? "true" : "false") + ",\n  \"findings\": " + std::to_string(r.findings()) + ",\n  \"source_copied\": " + (r.copied ? "true" : "false");
    out += ",\n  \"normal\": {\"compiler\": " + json_quote(r.compiler) + ", \"passing\": " + strings(steady) + ", \"failing\": " + strings(r.baseline.failing) + ", \"unsteady\": " + strings(r.baseline.unsteady) +
           ", \"not_run\": " + strings(r.baseline.not_run) + ", \"build_error\": " + json_quote(r.normal_error) + ", \"seconds\": " + std::to_string(r.normal_seconds) + "},\n  \"settings\": [";
    for (size_t i = 0; i < r.settings.size(); ++i) {
        const auto& s = r.settings[i];
        out += std::string(i ? "," : "") + "\n    {\"name\": " + json_quote(s.setting.name) + ", \"status\": " + json_quote(status_name(s)) + ", \"note\": " + json_quote(s.note) + ", \"error\": " + json_quote(s.error) +
               ", \"reference_error\": " + json_quote(s.reference_error) + ", \"built_fully\": " + (s.incomplete_build ? "false" : "true") + ", \"tests_expected\": " + std::to_string(s.expected) + ", \"tests_run\": " + std::to_string(s.ran) + ", \"tests_not_compared\": " + std::to_string(s.not_compared) + ", \"files\": " + std::to_string(s.reach.files) +
               ", \"files_applied\": " + std::to_string(s.reach.applied) + ", \"files_already\": " + std::to_string(s.reach.already) + ", \"seconds\": " + std::to_string(s.seconds) + ",\n     \"findings\": [";
        for (size_t k = 0; k < s.findings.size(); ++k) out += (k ? ",\n       " : "") + finding_json(s.findings[k]);
        out += "],\n     \"not_counted\": [";
        for (size_t k = 0; k < s.doubtful.size(); ++k) out += (k ? ",\n       " : "") + finding_json(s.doubtful[k]);
        out += "], \"passes_only_here\": " + strings(s.passes_only_here) + ", \"passes_not_repeated\": " + strings(s.passes_not_repeated) + ", \"not_repeated\": " + strings(s.not_repeated) + ", \"together\": " + strings(s.together) + ", \"configure\": " + strings(s.configure_command) + ", \"build\": " + strings(s.build_command) + "}";
    }
    return out + "\n  ]\n}\n";
}

}  // namespace rsob

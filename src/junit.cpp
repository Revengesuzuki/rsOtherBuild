#include "junit.h"

#include <cstdlib>
#include <map>
#include <stdexcept>

namespace rsob {
namespace {

std::string unescape(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '&') { out += s[i]; continue; }
        size_t end = s.find(';', i);
        if (end == std::string_view::npos || end - i > 10) { out += '&'; continue; }
        std::string_view e = s.substr(i + 1, end - i - 1);
        if (e == "lt") out += '<';
        else if (e == "gt") out += '>';
        else if (e == "amp") out += '&';
        else if (e == "quot") out += '"';
        else if (e == "apos") out += '\'';
        else if (e.size() > 1 && e[0] == '#') {
            std::string d(e.substr(1));
            long v = d[0] == 'x' ? std::strtol(d.c_str() + 1, nullptr, 16) : std::strtol(d.c_str(), nullptr, 10);
            if (v > 0 && v < 128) out += static_cast<char>(v);
            else out += '?';
        }
        i = end;
    }
    return out;
}

struct Tag {
    std::string name;
    std::map<std::string, std::string> attr;
    bool closing = false, empty = false;
};

// i points just past '<'; on return it points just past '>'.
Tag read_tag(std::string_view s, size_t& i) {
    Tag t;
    if (i < s.size() && s[i] == '/') { t.closing = true; ++i; }
    auto stop = [&](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '/' || c == '>' || c == '='; };
    while (i < s.size() && !stop(s[i])) t.name += s[i++];
    while (i < s.size() && s[i] != '>') {
        if (s[i] == '/') { t.empty = true; ++i; continue; }
        if (stop(s[i])) { ++i; continue; }
        std::string key;
        while (i < s.size() && !stop(s[i])) key += s[i++];
        while (i < s.size() && s[i] != '"' && s[i] != '\'' && s[i] != '>') ++i;
        if (i >= s.size() || s[i] == '>') break;
        char q = s[i++];
        size_t end = s.find(q, i);
        if (end == std::string_view::npos) throw std::runtime_error("JUnit: unterminated attribute");
        t.attr[key] = unescape(s.substr(i, end - i));
        i = end + 1;
        t.empty = false;
    }
    if (i >= s.size()) throw std::runtime_error("JUnit: unterminated tag");
    ++i;
    return t;
}

}  // namespace

std::vector<TestResult> parse_junit(std::string_view s) {
    std::vector<TestResult> out;
    bool in_case = false, in_output = false, closed = false;
    size_t i = 0;
    while (i < s.size()) {
        if (s[i] != '<') {
            size_t n = s.find('<', i);
            if (n == std::string_view::npos) n = s.size();
            if (in_output) out.back().output += unescape(s.substr(i, n - i));
            i = n;
            continue;
        }
        if (s.substr(i, 9) == "<![CDATA[") {
            size_t end = s.find("]]>", i);
            if (end == std::string_view::npos) throw std::runtime_error("JUnit: unterminated CDATA");
            if (in_output) out.back().output += s.substr(i + 9, end - i - 9);
            i = end + 3;
            continue;
        }
        if (s.substr(i, 2) == "<?" || s.substr(i, 2) == "<!") {
            size_t end = s.find('>', i);
            if (end == std::string_view::npos) throw std::runtime_error("JUnit: unterminated declaration");
            i = end + 1;
            continue;
        }
        Tag t = read_tag(s, ++i);
        if (t.name == "testsuite" && (t.closing || t.empty)) closed = true;
        if (t.name == "testcase") {
            in_case = !t.closing && !t.empty;
            if (t.closing) continue;
            TestResult r;
            r.name = t.attr["name"];
            r.seconds = std::strtod(t.attr["time"].c_str(), nullptr);
            const std::string& st = t.attr["status"];
            r.outcome = st == "run" ? Outcome::passed : st == "fail" ? Outcome::failed : Outcome::not_run;
            out.push_back(std::move(r));
        } else if (in_case && t.name == "failure" && !t.closing) {
            const std::string& message = t.attr["message"];
            if (out.back().outcome != Outcome::failed) continue;
            if (message.find("Timeout") != std::string::npos) out.back().outcome = Outcome::timed_out;
            else if (message != "Failed") out.back().reason = message;
        } else if (in_case && t.name == "system-out") {
            in_output = !t.closing && !t.empty;
        }
    }
    if (!closed) throw std::runtime_error("JUnit: the file ends early");
    return out;
}

}  // namespace rsob

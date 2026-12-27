#include "verdict.h"

#include <algorithm>
#include <map>

namespace rsob {
namespace {

using ByName = std::map<std::string, const TestResult*>;

// CTest allows the same name in different folders. Such a name keeps its worst result.
ByName index(const std::vector<TestResult>& v) {
    ByName m;
    for (const auto& r : v) {
        auto [it, fresh] = m.emplace(r.name, &r);
        if (!fresh && it->second->outcome == Outcome::passed) it->second = &r;
    }
    return m;
}

}  // namespace

bool is_finding(Kind k) { return k == Kind::failure || k == Kind::hang || k == Kind::no_build; }

Kind judge(const std::vector<TestResult>& normal, const std::vector<TestResult>& changed) {
    if (normal.empty() || changed.empty()) return Kind::unsteady;
    double slowest = 0;
    for (const auto& r : normal) {
        if (r.outcome != Outcome::passed) return Kind::unsteady;
        slowest = std::max(slowest, r.seconds);
    }
    size_t stopped = 0;
    bool slow = false;
    for (const auto& r : changed) {
        if (r.outcome == Outcome::passed || r.outcome == Outcome::not_run) return Kind::unsteady;
        if (r.outcome == Outcome::timed_out) {
            ++stopped;
            slow |= slowest * 10 > r.seconds;
        }
    }
    if (slow) return Kind::too_slow;
    for (const auto& r : changed)
        if (r.reason.find("killed") != std::string::npos) return Kind::killed;
    for (const auto& r : changed)
        if (r.output.find(": error while loading shared libraries: ") != std::string::npos) return Kind::not_started;
    return stopped == changed.size() ? Kind::hang : Kind::failure;
}

Baseline split_baseline(const std::vector<TestResult>& first, const std::vector<TestResult>& second) {
    Baseline b;
    ByName two = index(second);
    for (const auto& [name, r] : index(first)) {
        auto it = two.find(name);
        Outcome x = r->outcome, y = it == two.end() ? Outcome::not_run : it->second->outcome;
        if (x == Outcome::passed && y == Outcome::passed) {
            b.steady.push_back(*r);
            b.slowest = std::max({b.slowest, r->seconds, it->second->seconds});
        } else if (x == Outcome::passed || y == Outcome::passed) {
            b.unsteady.push_back(name);
        } else if (x == Outcome::not_run && y == Outcome::not_run) {
            b.not_run.push_back(name);
        } else {
            b.failing.push_back(name);
        }
    }
    return b;
}

std::vector<TestResult> differences(const Baseline& base, const std::vector<TestResult>& changed, std::vector<std::string>& unchecked) {
    std::vector<TestResult> out;
    ByName now = index(changed);
    for (const auto& r : base.steady) {
        auto it = now.find(r.name);
        if (it == now.end() || it->second->outcome == Outcome::not_run) unchecked.push_back(r.name);
        else if (it->second->outcome != Outcome::passed) out.push_back(*it->second);
    }
    return out;
}

std::vector<std::string> newly_passing(const Baseline& base, const std::vector<TestResult>& changed) {
    std::vector<std::string> out;
    ByName now = index(changed);
    for (const auto& name : base.failing)
        if (auto it = now.find(name); it != now.end() && it->second->outcome == Outcome::passed) out.push_back(name);
    return out;
}

double limit_for(double slowest_normal, double ceiling) { return std::min(ceiling, std::max(30.0, slowest_normal * 20)); }

}  // namespace rsob

#include "locate.h"

#include <algorithm>
#include <map>

#include "json.h"
#include "process.h"
#include "text.h"

namespace fs = std::filesystem;

namespace rsob {
namespace {

constexpr size_t most_groups = 5, most_together = 8;

Parts with(Parts a, const Parts& b) {
    a.insert(b.begin(), b.end());
    return a;
}

Parts without(Parts a, const Parts& b) {
    for (size_t p : b) a.erase(p);
    return a;
}

}  // namespace

Search find_groups(const Parts& all, const Run& run, int repeat, bool can_cure) {
    std::map<Parts, Trial> known;
    auto once = [&](const Parts& p) {
        auto it = known.find(p);
        return it != known.end() ? it->second : known.emplace(p, run(p, {})).first->second;
    };
    // The result if it is the same every time.
    auto always = [&](const Parts& p, const Parts& cured) {
        const Trial first = cured.empty() ? once(p) : run(p, cured);
        for (int i = 1; i < repeat && first != Trial::other; ++i)
            if (run(p, cured) != first) return Trial::other;
        return first;
    };
    Search out;
    auto nothing = [&](const std::string& why) {
        out.groups.clear();
        out.why_not = why;
        return out;
    };

    if (all.empty()) return nothing("no object file differs");
    if (once({}) != Trial::passes) return nothing("the test does not pass in a copy of the normal build");
    if (once(all) != Trial::fails)
        return nothing("the test does not fail in the same way when the changed object files are linked into the normal build. The cause may be a file that the build generates, or a part that is not built from C or C++");

    Parts rest = all;
    // Reading what another file has left on the stack makes that file look guilty too.
    auto only_cause = [&] {
        if (!can_cure || out.groups.size() < 2) return false;
        for (const Parts& g : out.groups) {
            const Parts others = without(all, g);
            if (always(others, g) != Trial::passes) continue;
            out.groups = {Parts(g)};
            return true;
        }
        return false;
    };
    while (true) {
        // `found` and `open` together fail. Each round finds the last part of `open` that is needed for that.
        Parts found;
        std::vector<size_t> open(rest.begin(), rest.end());
        while (once(found) != Trial::fails) {
            if (open.empty()) return nothing("how the test ends does not follow from which files are changed");
            if (found.size() == most_together) return nothing("the test fails only if more than " + std::to_string(most_together) + " files are changed together");
            size_t low = 0, high = open.size();  // the first `high` are enough, the first `low` are not
            while (high - low > 1) {
                const size_t middle = low + (high - low) / 2;
                const Parts tried(open.begin(), open.begin() + static_cast<long>(middle));
                (once(with(found, tried)) == Trial::fails ? high : low) = middle;
            }
            found.insert(open[high - 1]);
            open.resize(high - 1);
        }
        if (found.size() > 1)
            for (size_t p : Parts(found))
                if (once(without(found, {p})) == Trial::fails) found.erase(p);
        if (always(found, {}) != Trial::fails) return nothing("the test is not steady when only some files are changed");
        out.groups.push_back(found);
        rest = without(rest, found);
        const Trial others = always(rest, without(all, rest));
        if (only_cause() || others == Trial::passes) return out;
        if (others == Trial::other) return nothing("with the most likely files left out, the test neither passes nor fails in the same way. Files of the two builds may not fit together");
        if (out.groups.size() == most_groups) return nothing("the test fails for more than " + std::to_string(most_groups) + " separate reasons. A mistake in a header that many files include can do that");
    }
}

std::vector<Object> read_objects(const fs::path& build_dir) {
    std::vector<Object> out;
    const std::string text = read_file(build_dir / "compile_commands.json");
    if (text.empty()) return out;
    std::set<fs::path> seen;
    for (const Json& e : Json::parse(text).array) {
        std::vector<std::string> argv;
        if (e["arguments"].type == Json::Type::array)
            for (const Json& a : e["arguments"].array) argv.push_back(a.string);
        else
            argv = shell_split(e["command"].string);
        auto o = std::find(argv.begin(), argv.end(), "-o");
        if (o == argv.end() || ++o == argv.end()) continue;
        const fs::path folder = e["directory"].string;
        Object x;
        x.folder = folder;
        x.file = (folder / *o).lexically_normal().lexically_relative(build_dir.lexically_normal());
        x.source = (folder / e["file"].string).lexically_normal().string();
        if (x.file.extension() != ".o" || x.file.empty() || *x.file.begin() == ".." || !seen.insert(x.file).second) continue;
        for (auto part = x.file.begin(); part != x.file.end(); ++part)
            if (*part == "CMakeFiles" && std::next(part) != x.file.end()) { x.target = std::next(part)->stem().string(); break; }
        x.argv = std::move(argv);
        out.push_back(std::move(x));
    }
    return out;
}

}  // namespace rsob

#pragma once
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace rsob {

struct Command {
    std::vector<std::string> argv;
    std::vector<std::pair<std::string, std::string>> env;  // added to ours
    std::filesystem::path cwd;
    std::filesystem::path log;  // stdout and stderr are appended here
    double timeout = 0;         // seconds, 0 means no limit
};

struct Exit {
    int code = -1;  // 128 + signal when killed, 127 when it could not start
    bool timed_out = false;
    bool ok() const { return code == 0 && !timed_out; }
};

Exit run(const Command& c);
// Runs a short command and returns what it printed to stdout; empty if it failed.
std::string capture(const std::vector<std::string>& argv);
// Full path of a program, or empty.
// Takes "." and the like out of PATH. Otherwise a file in the current folder, which is often the project
// itself, could run in place of cmake or a compiler.
void drop_relative_path_entries();
std::string find_program(const std::string& name);
// Ctrl+C stops the running child as well.
void install_signal_handlers();

std::string read_file(const std::filesystem::path& p);

}  // namespace rsob

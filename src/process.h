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
    size_t most_memory = 0;     // bytes, 0 means no limit. Beyond it, what the command has started is killed. If it still grows to six times as much, it is stopped too
};

struct Exit {
    int code = -1;  // 128 + signal when killed, 127 when it could not start
    bool timed_out = false;
    bool ok() const { return code == 0 && !timed_out; }
};

Exit run(const Command& c);
// An empty file in /tmp that is deleted at the end, also if the run is interrupted.
class TempFile {
public:
    TempFile();
    ~TempFile();
    TempFile(const TempFile&) = delete;
    TempFile& operator=(const TempFile&) = delete;
    std::string path() const;  // empty if it could not be made

private:
    size_t slot_;
};
// Runs a short command and returns what it printed to stdout; empty if it failed.
std::string capture(const std::vector<std::string>& argv);
// Full path of a program, or empty.
// Takes "." and the like out of PATH. Otherwise a file in the current folder, which is often the project
// itself, could run in place of cmake or a compiler.
void drop_relative_path_entries();
std::string find_program(const std::string& name);
// Ctrl+C stops the running child as well.
void install_signal_handlers();

// Memory of this machine in bytes.
size_t total_memory();

std::string read_file(const std::filesystem::path& p);

}  // namespace rsob

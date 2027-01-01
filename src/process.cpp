#include "process.h"

#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <thread>

namespace rsob {
namespace {

volatile sig_atomic_t g_child = 0;
bool g_keep_pipe_signal = false;  // whether our own parent ignores it, and children are to do the same
char g_temp[4][32] = {};  // names of the temporary files there are now

// Ninja starts each step in a process group of its own and stops them all if it is asked to end. So the group
// of `pid` is asked first, and killed if it is still there after three seconds. Also runs in a signal handler.
void stop_group(pid_t pid) {
    kill(-pid, SIGTERM);
    const timespec nap = {0, 20'000'000};
    for (int i = 0; i < 150; ++i) {
        waitpid(pid, nullptr, WNOHANG);
        if (kill(-pid, 0) != 0) return;
        nanosleep(&nap, nullptr);
    }
    kill(-pid, SIGKILL);
}

// Memory that a process has in use, in bytes.
size_t memory_of(pid_t pid) {
    size_t all = 0, resident = 0;
    std::ifstream("/proc/" + std::to_string(pid) + "/statm") >> all >> resident;
    return resident * static_cast<size_t>(sysconf(_SC_PAGESIZE));
}

// Kills the other processes in the group of `leader`.
void kill_followers(pid_t leader) {
    std::error_code ec;
    for (std::filesystem::directory_iterator it("/proc", ec), end; !ec && it != end; it.increment(ec)) {
        const pid_t pid = std::atoi(it->path().filename().c_str());
        if (pid > 0 && pid != leader && getpgid(pid) == leader) kill(pid, SIGKILL);
    }
}

void on_signal(int sig) {
    if (g_child > 0) stop_group(static_cast<pid_t>(g_child));
    for (const auto& name : g_temp)
        if (name[0] != '\0') unlink(name);
    _exit(128 + sig);
}

std::vector<char*> pointers(std::vector<std::string>& v) {
    std::vector<char*> p;
    for (auto& s : v) p.push_back(s.data());
    p.push_back(nullptr);
    return p;
}

}  // namespace

TempFile::TempFile() : slot_(0) {
    while (slot_ + 1 < std::size(g_temp) && g_temp[slot_][0] != '\0') ++slot_;
    std::strcpy(g_temp[slot_], "/tmp/rsotherbuild-XXXXXX");
    if (const int fd = mkstemp(g_temp[slot_]); fd >= 0) close(fd);
    else g_temp[slot_][0] = '\0';
}

TempFile::~TempFile() {
    if (g_temp[slot_][0] != '\0') unlink(g_temp[slot_]);
    g_temp[slot_][0] = '\0';
}

std::string TempFile::path() const { return g_temp[slot_]; }

void install_signal_handlers() {
    struct sigaction a {};
    a.sa_handler = on_signal;
    for (int s : {SIGINT, SIGTERM, SIGHUP, SIGQUIT}) {
        struct sigaction old {};
        // nohup asks to ignore SIGHUP, and that has to last
        if (sigaction(s, nullptr, &old) == 0 && old.sa_handler != SIG_IGN) sigaction(s, &a, nullptr);
    }
    // where a parent process ignores this one, the exit codes of our own children are lost
    signal(SIGCHLD, SIG_DFL);
    // if nobody reads what we print any more, the files for --json and --markdown are written all the same
    g_keep_pipe_signal = signal(SIGPIPE, SIG_IGN) == SIG_IGN;
}

Exit run(const Command& c) {
    std::vector<std::string> argv = c.argv, env;
    // CMake looks for itself by the name it was called with, and in the current folder first.
    if (std::string found = find_program(argv[0]); !found.empty()) argv[0] = found;
    for (char** e = environ; *e; ++e) {
        std::string entry = *e;
        bool replaced = false;
        for (const auto& [k, v] : c.env) replaced |= entry.compare(0, k.size() + 1, k + "=") == 0;
        if (!replaced) env.push_back(std::move(entry));
    }
    for (const auto& [k, v] : c.env) env.push_back(k + "=" + v);
    auto args = pointers(argv), envp = pointers(env);
    std::string cwd = c.cwd.string(), log = c.log.empty() ? "/dev/null" : c.log.string();

    pid_t pid = fork();
    if (pid < 0) return {};
    if (pid == 0) {
        setpgid(0, 0);
        int in = open("/dev/null", O_RDONLY), out = open(log.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (in < 0 || out < 0) _exit(127);
        dup2(in, 0);
        dup2(out, 1);
        dup2(out, 2);
        if (!cwd.empty() && chdir(cwd.c_str()) != 0) _exit(127);
        for (int s : {SIGINT, SIGTERM, SIGHUP, SIGQUIT}) signal(s, SIG_DFL);
        if (!g_keep_pipe_signal) signal(SIGPIPE, SIG_DFL);
        execvpe(args[0], args.data(), envp.data());
        _exit(127);
    }
    setpgid(pid, pid);
    g_child = pid;

    using clock = std::chrono::steady_clock;
    auto end = clock::now() + std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(c.timeout));
    const bool look = c.timeout > 0 || c.most_memory > 0;  // from time to time, and not only at the end
    bool killed = false;
    Exit r;
    int status = 0;
    auto nap = std::chrono::milliseconds(1);
    while (true) {
        // the child is left as a zombie at first, so that its number can't go to a process that is not ours
        siginfo_t done {};
        const int w = waitid(P_PID, static_cast<id_t>(pid), &done, WEXITED | WNOWAIT | (look ? WNOHANG : 0));
        if (w == 0 && done.si_pid == pid) break;
        if (w < 0 && errno != EINTR) break;
        if (c.timeout > 0 && clock::now() > end) {
            r.timed_out = true;
            break;
        }
        if (c.most_memory > 0) {
            const size_t memory = memory_of(pid);
            if (memory < c.most_memory) killed = false;
            else if (!killed) {
                kill_followers(pid);
                killed = true;
            } else if (memory > 6 * c.most_memory) {
                stop_group(pid);
                break;
            }
        }
        if (look) std::this_thread::sleep_for(nap);
        if (nap < std::chrono::milliseconds(50)) nap *= 2;
    }
    if (r.timed_out) stop_group(pid);
    else kill(-pid, SIGKILL);  // anything the child left behind in its group
    if (waitpid(pid, &status, 0) != pid) status = 127 << 8;
    g_child = 0;
    r.code = WIFEXITED(status) ? WEXITSTATUS(status) : WIFSIGNALED(status) ? 128 + WTERMSIG(status) : -1;
    return r;
}

size_t total_memory() { return static_cast<size_t>(sysconf(_SC_PHYS_PAGES)) * static_cast<size_t>(sysconf(_SC_PAGESIZE)); }

std::string capture(const std::vector<std::string>& argv) {
    const TempFile file;
    if (file.path().empty()) return {};
    return run({argv, {}, {}, file.path(), 60}).ok() ? read_file(file.path()) : std::string();
}

void drop_relative_path_entries() {
    const char* path = std::getenv("PATH");
    if (!path) return;
    std::string kept;
    std::stringstream dirs(path);
    for (std::string d; std::getline(dirs, d, ':');)
        if (!d.empty() && d[0] == '/') kept += (kept.empty() ? "" : ":") + d;
    setenv("PATH", kept.empty() ? "/usr/bin:/bin" : kept.c_str(), 1);
}

std::string find_program(const std::string& name) {
    namespace fs = std::filesystem;
    auto runnable = [](const fs::path& p) {
        std::error_code ec;
        return fs::is_regular_file(p, ec) && access(p.c_str(), X_OK) == 0;
    };
    if (name.find('/') != std::string::npos) return runnable(name) ? fs::absolute(name).string() : std::string();
    const char* path = std::getenv("PATH");
    std::stringstream dirs(path ? path : "/usr/bin:/bin");
    for (std::string d; std::getline(dirs, d, ':');) {
        fs::path p = fs::path(d.empty() ? "." : d) / name;
        if (runnable(p)) return fs::absolute(p).string();
    }
    return {};
}

std::string read_file(const std::filesystem::path& p) {
    // in pieces, because files in /proc have no size, and without a second copy, because logs can be large
    std::string out;
    std::error_code ec;
    if (const auto size = std::filesystem::file_size(p, ec); !ec) out.reserve(size);
    std::ifstream in(p, std::ios::binary);
    char piece[65536];
    while (in.read(piece, sizeof piece), in.gcount() > 0) out.append(piece, static_cast<size_t>(in.gcount()));
    return out;
}

}  // namespace rsob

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

void on_signal(int sig) {
    if (g_child > 0) stop_group(static_cast<pid_t>(g_child));
    _exit(128 + sig);
}

std::vector<char*> pointers(std::vector<std::string>& v) {
    std::vector<char*> p;
    for (auto& s : v) p.push_back(s.data());
    p.push_back(nullptr);
    return p;
}

}  // namespace

void install_signal_handlers() {
    struct sigaction a {};
    a.sa_handler = on_signal;
    for (int s : {SIGINT, SIGTERM, SIGHUP}) {
        struct sigaction old {};
        // nohup asks to ignore SIGHUP, and that has to last
        if (sigaction(s, nullptr, &old) == 0 && old.sa_handler != SIG_IGN) sigaction(s, &a, nullptr);
    }
    // where a parent process ignores this one, the exit codes of our own children are lost
    signal(SIGCHLD, SIG_DFL);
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
        for (int s : {SIGINT, SIGTERM, SIGHUP}) signal(s, SIG_DFL);
        execvpe(args[0], args.data(), envp.data());
        _exit(127);
    }
    setpgid(pid, pid);
    g_child = pid;

    using clock = std::chrono::steady_clock;
    auto end = clock::now() + std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(c.timeout));
    Exit r;
    int status = 0;
    auto nap = std::chrono::milliseconds(1);
    while (true) {
        // the child is left as a zombie at first, so that its number can't go to a process that is not ours
        siginfo_t done {};
        const int w = waitid(P_PID, static_cast<id_t>(pid), &done, WEXITED | WNOWAIT | (c.timeout > 0 ? WNOHANG : 0));
        if (w == 0 && done.si_pid == pid) break;
        if (w < 0 && errno != EINTR) break;
        if (c.timeout > 0 && clock::now() > end) {
            r.timed_out = true;
            break;
        }
        if (c.timeout > 0) std::this_thread::sleep_for(nap);
        if (nap < std::chrono::milliseconds(50)) nap *= 2;
    }
    if (r.timed_out) stop_group(pid);
    else kill(-pid, SIGKILL);  // anything the child left behind in its group
    if (waitpid(pid, &status, 0) != pid) status = 127 << 8;
    g_child = 0;
    r.code = WIFEXITED(status) ? WEXITSTATUS(status) : WIFSIGNALED(status) ? 128 + WTERMSIG(status) : -1;
    return r;
}

std::string capture(const std::vector<std::string>& argv) {
    char name[] = "/tmp/rsotherbuild-XXXXXX";
    int fd = mkstemp(name);
    if (fd < 0) return {};
    close(fd);
    Exit e = run({argv, {}, {}, name, 60});
    std::string out = e.ok() ? read_file(name) : std::string();
    unlink(name);
    return out;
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
    std::ifstream in(p, std::ios::binary);
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
}

}  // namespace rsob

// hrcpp: watch C++ sources, rebuild and restart. Like nodemon or air, for any build system.
#define HRCPP_IMPLEMENTATION
#include "hrcpp.h"

#include <signal.h>
#include <sys/file.h>

namespace
{
    volatile sig_atomic_t stopping = 0;
    void stop(int) { stopping = 1; }

    const char* const USAGE =
        "usage: hrcpp [-d] [-w DIR]... [-x NAME]... [-b BUILD_COMMAND] [-- PROGRAM ARGS...]\n"
        "       hrcpp stop\n"
        "  -d       run as a daemon: output goes to .hrcpp.log, one per directory\n"
        "  stop     stop the daemon started in this directory\n"
        "  -w DIR   watch this directory (default: .)\n"
        "  -x NAME  skip directories or files with this name\n"
        "  -b CMD   shell command to run after a change\n"
        "  --       program to (re)start once the build succeeds\n";

    void napMilliseconds(int ms) { usleep(static_cast<useconds_t>(ms) * 1000); }

    // Hidden directories and CMake build trees are skipped, so a build cannot retrigger itself.
    std::map<std::string, std::pair<std::uint64_t, std::uint64_t>> snapshot(std::vector<std::string> pending,
                                                                           const std::vector<std::string>& excluded)
    {
        std::map<std::string, std::pair<std::uint64_t, std::uint64_t>> files;
        while (!pending.empty())
        {
            const std::string directory = pending.back();
            pending.pop_back();
            for (const hrcpp::detail::Entry& entry : hrcpp::detail::list(directory))
            {
                const std::string name = entry.path.substr(entry.path.rfind('/') + 1);
                if (name[0] == '.' || std::find(excluded.begin(), excluded.end(), name) != excluded.end()) continue;
                if (entry.directory)
                {
                    if (access((entry.path + "/CMakeCache.txt").c_str(), F_OK) != 0) pending.push_back(entry.path);
                }
                else if (hrcpp::detail::isSource(entry.path) || hrcpp::detail::isHeader(entry.path) ||
                         hrcpp::detail::hasExtension(entry.path, " .c .cmake ") || name == "CMakeLists.txt" ||
                         name == "Makefile")
                    files[entry.path] = {entry.time, entry.size};
            }
        }
        return files;
    }

    // Its own process group, so stopping it also stops whatever it started.
    pid_t start(const std::vector<std::string>& words)
    {
        std::vector<std::string> copy = words;
        std::vector<char*> argv;
        for (std::string& word : copy) argv.push_back(&word[0]);
        argv.push_back(nullptr);

        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0); // a background group cannot read the tty
        posix_spawnattr_t attributes;
        posix_spawnattr_init(&attributes);
        posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP);
        pid_t child = 0;
        const int error = posix_spawnp(&child, argv[0], &actions, &attributes, argv.data(), environ);
        posix_spawnattr_destroy(&attributes);
        posix_spawn_file_actions_destroy(&actions);
        if (error == 0) return child;
        std::fprintf(stderr, "[hrcpp] cannot run %s\n", words[0].c_str());
        return 0;
    }

    // SIGTERM, then SIGKILL after five seconds.
    void terminate(pid_t& child)
    {
        if (!child) return;
        kill(-child, SIGTERM);
        for (int i = 0; i < 500 && waitpid(child, nullptr, WNOHANG) == 0; ++i) napMilliseconds(10);
        if (kill(-child, SIGKILL) == 0) waitpid(child, nullptr, 0);
        child = 0;
    }

    bool build(const std::string& command)
    {
        if (command.empty()) return true;
        pid_t child = start({"/bin/sh", "-c", command});
        int status = -1;
        while (child && waitpid(child, &status, WNOHANG) == 0)
        {
            if (stopping) terminate(child);
            else napMilliseconds(20);
        }
        return child && WIFEXITED(status) && WEXITSTATUS(status) == 0;
    }

    // The daemon holds a lock on its pid file for as long as it lives, so a stale file is harmless.
    const char* const PID_FILE = ".hrcpp.pid";

    int stopDaemon()
    {
        const int file = open(PID_FILE, O_RDONLY | O_CLOEXEC);
        if (file < 0 || flock(file, LOCK_EX | LOCK_NB) == 0)
        {
            std::fprintf(stderr, "[hrcpp] no daemon is running in this directory\n");
            return 1;
        }
        char text[32] = {};
        const pid_t daemon = read(file, text, sizeof text - 1) > 0 ? static_cast<pid_t>(std::atol(text)) : 0;
        if (daemon <= 0 || kill(daemon, SIGTERM) != 0)
        {
            std::fprintf(stderr, "[hrcpp] cannot signal the daemon, try again\n");
            return 1;
        }
        flock(file, LOCK_EX); // returns once it has exited
        unlink(PID_FILE);
        return 0;
    }

    // Returns only in the detached child; the caller's process exits here.
    void daemonize()
    {
        const int file = open(PID_FILE, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
        const int log = open(".hrcpp.log", O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
        if (file < 0 || log < 0 || flock(file, LOCK_EX | LOCK_NB) != 0)
        {
            std::fprintf(stderr, "[hrcpp] cannot start: a daemon already runs here, or the directory is read-only\n");
            std::exit(1);
        }
        const pid_t child = fork();
        if (child < 0) std::exit(1);
        if (child > 0)
        {
            // Written by the parent, so "stop" works as soon as this command returns.
            const std::string text = std::to_string(child) + "\n";
            if (ftruncate(file, 0) != 0 || write(file, text.data(), text.size()) < 0) kill(child, SIGTERM);
            std::printf("[hrcpp] running in the background (pid %d), log: .hrcpp.log\n", static_cast<int>(child));
            std::exit(0);
        }
        setsid();
        const int nothing = open("/dev/null", O_RDONLY);
        dup2(nothing, 0);
        dup2(log, 1);
        dup2(log, 2);
    }
}

int main(int argc, char** argv)
{
    std::vector<std::string> directories, excluded, program;
    std::string command;
    bool background = false;
    if (argc == 2 && std::string(argv[1]) == "stop") return stopDaemon();
    for (int i = 1; i < argc; ++i)
    {
        const std::string argument = argv[i];
        if (argument == "--")
        {
            program.assign(argv + i + 1, argv + argc);
            break;
        }
        if (argument == "-d") background = true;
        else if (i + 1 < argc && argument == "-w") directories.push_back(hrcpp::detail::normalize(argv[++i]));
        else if (i + 1 < argc && argument == "-x") excluded.push_back(argv[++i]);
        else if (i + 1 < argc && argument == "-b") command = argv[++i];
        else
        {
            std::fputs(USAGE, argument == "-h" || argument == "--help" ? stdout : stderr);
            return argument == "-h" || argument == "--help" ? 0 : 2;
        }
    }
    if (command.empty() && program.empty())
    {
        std::fputs(USAGE, stderr);
        return 2;
    }
    if (directories.empty()) directories.push_back(".");

    // Before daemonize(), so a "stop" right after start is not lost.
    signal(SIGINT, stop);
    signal(SIGTERM, stop);
    signal(SIGHUP, stop);
    if (background) daemonize();

    pid_t running = 0;
    auto built = snapshot(directories, excluded);
    bool changed = true;
    while (!stopping)
    {
        if (changed)
        {
            std::fprintf(stderr, "[hrcpp] building\n");
            if (build(command))
            {
                terminate(running);
                if (!program.empty() && !stopping) running = start(program);
            }
            else if (!stopping) std::fprintf(stderr, "[hrcpp] build failed, waiting for changes\n");
            changed = false;
        }
        napMilliseconds(200);
        if (running && waitpid(running, nullptr, WNOHANG) == running)
        {
            kill(-running, SIGKILL); // leftovers in its group
            running = 0;
            std::fprintf(stderr, "[hrcpp] program exited, waiting for changes\n");
        }
        auto files = snapshot(directories, excluded);
        if (files == built) continue;
        napMilliseconds(200); // let a save finish
        auto settled = snapshot(directories, excluded);
        if (settled != files) continue;
        built.swap(settled);
        changed = true;
    }
    terminate(running);
}

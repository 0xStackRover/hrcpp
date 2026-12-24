// hrcpp: watch C++ sources, rebuild and restart. Like nodemon or air, for any build system.
#define HRCPP_IMPLEMENTATION
#include "hrcpp.h"

#include <signal.h>

namespace
{
    volatile sig_atomic_t stopping = 0;
    void stop(int) { stopping = 1; }

    const char* const USAGE =
        "usage: hrcpp [-w DIR]... [-x NAME]... [-b BUILD_COMMAND] [-- PROGRAM ARGS...]\n"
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
}

int main(int argc, char** argv)
{
    std::vector<std::string> directories, excluded, program;
    std::string command;
    for (int i = 1; i < argc; ++i)
    {
        const std::string argument = argv[i];
        if (argument == "--")
        {
            program.assign(argv + i + 1, argv + argc);
            break;
        }
        if (i + 1 < argc && argument == "-w") directories.push_back(hrcpp::detail::normalize(argv[++i]));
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

    signal(SIGINT, stop);
    signal(SIGTERM, stop);
    signal(SIGHUP, stop);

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

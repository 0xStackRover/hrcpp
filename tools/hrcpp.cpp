// hrcpp: watch sources, rebuild and restart. Like nodemon or air, for any compiled language.
#define HRCPP_IMPLEMENTATION
#include "hrcpp.h"

#include <atomic>

#ifndef HRCPP_HELPER_DIR // relative to the command; CMake sets it for lib64 and the like
    #define HRCPP_HELPER_DIR "../lib/hrcpp"
#endif

#include <climits>
#include <signal.h>
#include <sys/file.h>

namespace
{
    volatile sig_atomic_t stopping = 0;
    volatile sig_atomic_t interrupted = 0; // Ctrl+C, as opposed to "hrcpp stop"
    void stop(int signal)
    {
        stopping = 1;
        interrupted = signal == SIGINT;
    }

    using hrcpp::detail::note;

    const char* const USAGE = "usage: hrcpp [-d] [-w DIR]... [-x NAME]... [-e EXT]... [-o OBJECT_DIR]... [-b "
                              "BUILD_COMMAND] [-- PROGRAM ARGS...]\n"
                              "       hrcpp           set the project up if needed, then build, run and hot reload it\n"
                              "       hrcpp init      only write the .hrcpp file\n"
                              "       hrcpp attach PID  hot reload a program that is already running (needs gdb)\n"
                              "       hrcpp stop\n"
                              "  -d       run as a daemon: output goes to .hrcpp.log, one per directory\n"
                              "  stop     stop the daemon started in this directory\n"
                              "  -w DIR   watch this directory (default: .)\n"
                              "  -x NAME  skip directories or files with this name\n"
                              "  -e EXT   also watch this extension, e.g. .proto\n"
                              "  -b CMD   shell command to run after a change\n"
                              "  -o DIR   object files of your build: replace changed functions in the running\n"
                              "           program instead of restarting it\n"
                              "  --       program to (re)start once the build succeeds\n"
                              "Without -b and --, options are read from .hrcpp in this directory.\n";

    void napMilliseconds(int ms)
    {
        usleep(static_cast<useconds_t>(ms) * 1000);
    }

    using Snapshot = std::map<std::string, hrcpp::detail::Stamp>; // by path

    struct Options
    {
        std::vector<std::string> directories, excluded, program, objects;
        std::string extensions = " .c .cmake .rs .go .zig .d .odin .nim .swift ";
        std::string command;
        pid_t attach = 0; // an already running program to patch, instead of one to start
    };

    // ---- Watching -----------------------------------------------------------------------------

    bool isWatched(const std::string& path, const std::string& name, const Options& options)
    {
        return hrcpp::detail::isSource(path) || hrcpp::detail::isHeader(path) ||
               hrcpp::detail::hasExtension(path, options.extensions.c_str()) || name == "CMakeLists.txt" ||
               name == "CMakePresets.json" || name == "CMakeUserPresets.json" || name == "Makefile" ||
               name == "Cargo.toml" || name == "go.mod";
    }

    // Hidden directories and build trees are skipped, so a build cannot retrigger itself.
    Snapshot snapshot(const Options& options)
    {
        Snapshot files;
        std::vector<std::string> pending = options.directories;
        while (!pending.empty())
        {
            const std::string directory = pending.back();
            pending.pop_back();
            for (const hrcpp::detail::Entry& entry : hrcpp::detail::list(directory))
            {
                const std::string name = entry.path.substr(entry.path.rfind('/') + 1);
                const auto& excluded = options.excluded;
                if (name[0] == '.' || std::find(excluded.begin(), excluded.end(), name) != excluded.end()) continue;
                if (entry.directory)
                {
                    if (!hrcpp::detail::isBuildTree(entry.path)) pending.push_back(entry.path);
                }
                else if (isWatched(entry.path, name, options))
                    files[entry.path] = entry.stamp;
            }
        }
        return files;
    }

    // ---- Processes ----------------------------------------------------------------------------

    // The program runs in a process group of its own, which may not read the terminal. So hrcpp
    // reads it and passes what is typed on through a pipe.
    std::atomic<int> g_Input(-1); // write end of the current program's input

    void forwardInput()
    {
        char data[4096];
        for (;;)
        {
            const ssize_t got = read(0, data, sizeof data);
            if (got < 0 && errno == EINTR) continue;
            if (got <= 0) break;
            const int to = g_Input;
            if (to >= 0 && write(to, data, static_cast<std::size_t>(got)) < 0 && errno != EPIPE && errno != EAGAIN)
                break;
        }
        const int to = g_Input.exchange(-2); // no more input, now or for a later program
        if (to >= 0) close(to);
    }

    // Its own process group, so stopping it also stops whatever it started.
    pid_t start(const std::vector<std::string>& words, bool withInput = false)
    {
        std::vector<std::string> copy = words;
        std::vector<char*> argv;
        for (std::string& word : copy)
            argv.push_back(&word[0]);
        argv.push_back(nullptr);

        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        int input[2] = {-1, -1};
        if (withInput && g_Input != -2 && pipe2(input, O_CLOEXEC) == 0)
        {
            fcntl(input[1], F_SETFL, O_NONBLOCK); // a program that does not read must not block hrcpp
            posix_spawn_file_actions_adddup2(&actions, input[0], 0);
        }
        else
            posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
        posix_spawnattr_t attributes;
        posix_spawnattr_init(&attributes);
        sigset_t defaults; // hrcpp ignores these; the program must not
        sigemptyset(&defaults);
        sigaddset(&defaults, SIGPIPE);
        sigaddset(&defaults, SIGTTIN);
        posix_spawnattr_setsigdefault(&attributes, &defaults);
        posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGDEF);
        pid_t child = 0;
        const int error = posix_spawnp(&child, argv[0], &actions, &attributes, argv.data(), environ);
        posix_spawnattr_destroy(&attributes);
        posix_spawn_file_actions_destroy(&actions);
        if (input[0] >= 0)
        {
            close(input[0]);
            const int old = g_Input.exchange(error == 0 ? input[1] : -1);
            if (old >= 0) close(old);
            if (error != 0) close(input[1]);
        }
        if (error == 0) return child;
        note("error: cannot run " + words[0]);
        return 0;
    }

    // SIGTERM, then SIGKILL after five seconds.
    void terminate(pid_t& child)
    {
        if (!child) return;
        kill(-child, SIGTERM);
        bool reaped = false;
        // The whole group: "sh -c" dies at once while the program under it is still cleaning up.
        for (int i = 0; i < 500; ++i)
        {
            reaped = reaped || waitpid(child, nullptr, WNOHANG) == child;
            if (reaped && kill(-child, 0) != 0) break;
            napMilliseconds(10);
        }
        kill(-child, SIGKILL);
        if (!reaped) waitpid(child, nullptr, 0);
        child = 0;
    }

    bool build(const std::string& command)
    {
        if (command.empty()) return true;
        pid_t child = start({"/bin/sh", "-c", command});
        int status = -1;
        while (child && waitpid(child, &status, WNOHANG) == 0)
        {
            if (stopping)
                terminate(child);
            else
                napMilliseconds(20);
        }
        return child && WIFEXITED(status) && WEXITSTATUS(status) == 0;
    }

    // ---- Configuration ------------------------------------------------------------------------

    bool readConfig(Options& options)
    {
        if (access(".hrcpp", F_OK) != 0) return false;
        hrcpp::detail::Config config;
        std::string error;
        if (!hrcpp::detail::readConfig(".hrcpp", config, error))
        {
            std::fprintf(stderr, "[hrcpp] %s\n", error.c_str());
            std::exit(2);
        }
        options.directories.insert(options.directories.end(), config.watch.begin(), config.watch.end());
        options.excluded.insert(options.excluded.end(), config.excluded.begin(), config.excluded.end());
        for (const std::string& extension : config.extensions)
            options.extensions += extension + " ";
        options.objects.insert(options.objects.end(), config.objects.begin(), config.objects.end());
        options.command = config.build;
        if (!config.run.empty()) options.program = {"/bin/sh", "-c", config.run};
        return true;
    }

    bool exists(const char* path)
    {
        return access(path, F_OK) == 0;
    }

    bool hasMakefile()
    {
        return exists("Makefile") || exists("makefile") || exists("GNUmakefile");
    }

    // The compiler this project's Makefile uses, so that adding flags does not change it.
    std::string makeVariable(const std::string& name, const std::string& fallback)
    {
        const char* temp = std::getenv("TMPDIR");
        std::string file = std::string(temp && *temp ? temp : "/tmp") + "/hrcpp-make-XXXXXX";
        const int created = mkstemp(&file[0]);
        if (created < 0) return fallback;
        close(created);
        const std::string rule = "hrcpp-print:;@echo '$(" + name + ")'";
        const bool ok = hrcpp::detail::execute({"make", "-s", "--eval", rule, "hrcpp-print"}, file);
        std::string value = hrcpp::detail::readFile(file);
        unlink(file.c_str());
        value.erase(value.find_last_not_of(" \r\n") + 1);
        const bool plain = value.find_first_of("\n\"`$\\") == std::string::npos;
        return ok && plain && !value.empty() ? value : fallback;
    }

    // What patching needs from the compiler, checked against the compiler that will be used.
    std::string patchFlags(const std::string& compiler)
    {
        std::string flags = "-g -gdwarf-4 -fPIC -ffunction-sections -fpatchable-function-entry=16 -fno-inline";
        const std::string probe = compiler + " -Werror -fsemantic-interposition -x c++ -E /dev/null";
        if (hrcpp::detail::execute({"/bin/sh", "-c", probe}, "/dev/null")) flags += " -fsemantic-interposition";
        return flags;
    }

    // The .hrcpp file for the project in this directory, "" when its build tool is not recognised.
    std::string setup()
    {
        // A bare -j would start one compiler per source file.
        const std::string jobs = std::to_string(std::max(1u, std::thread::hardware_concurrency()));
        if (exists("Cargo.toml")) return "build = cargo build\nrun = cargo run\n";
        if (exists("go.mod")) return "build = go build -o app .\nrun = ./app\n";
        if (exists("build.zig")) return "build = zig build\nrun = zig build run\n";
        if (exists("CMakeLists.txt"))
        {
            const char* compiler = std::getenv("CXX");
            const std::string flags = "-O2 " + patchFlags(compiler && *compiler ? compiler : "c++");
            const bool presets = exists("CMakePresets.json");
            return std::string(presets ? "# This project has presets: see \"CMake presets\" in the guide if this "
                                         "does not configure.\n"
                                       : "") +
                   "# A build directory of hrcpp's own, so that yours stays as it is.\n"
                   "build = cmake -S . -B .hrcpp-build \"-DCMAKE_C_FLAGS=" +
                   flags + "\" \"-DCMAKE_CXX_FLAGS=" + flags +
                   "\" -DCMAKE_EXE_LINKER_FLAGS=-rdynamic && cmake --build .hrcpp-build -j " + jobs +
                   "\n"
                   "objects = .hrcpp-build\n";
        }
        if (hasMakefile())
        {
            const std::string cc = makeVariable("CC", "cc"), cxx = makeVariable("CXX", "c++");
            const std::string flags = patchFlags(cxx) + " -rdynamic";
            return "build = make -j " + jobs + " CC=\"" + cc + " " + flags + "\" CXX=\"" + cxx + " " + flags +
                   "\"\nobjects = .\n";
        }
        return "";
    }

    // `guess`: write a plain compile line even when there is nothing to recognise.
    bool writeConfig(bool guess)
    {
        struct stat existing;
        if (lstat(".hrcpp", &existing) == 0) // a dangling link too: writing would follow it
        {
            std::fprintf(stderr, "[hrcpp] .hrcpp already exists\n");
            return false;
        }
        std::string lines = setup();
        bool sources = false;
        for (const hrcpp::detail::Entry& entry : hrcpp::detail::list("."))
            sources = sources || hrcpp::detail::isSource(entry.path);
        if (lines.empty() && (guess || sources)) lines = "build = c++ -std=c++17 *.cpp -o app\nrun = ./app\n";
        if (lines.empty())
        {
            std::fprintf(stderr, "[hrcpp] nothing to set up here: say how to build with -b and what to run after --\n");
            return false;
        }
        std::ofstream(".hrcpp") << "# Written by hrcpp; change what you like. \"run = ./program\" names the program.\n"
                                   "watch = .\n"
                                << lines;
        note("wrote .hrcpp");
        return true;
    }

    int init()
    {
        return writeConfig(true) ? 0 : 1;
    }

    // Programs (not libraries) under `directory`.
    std::vector<std::string> findPrograms(const std::string& directory)
    {
        std::vector<std::string> found, pending(1, directory);
        while (!pending.empty())
        {
            const std::string current = pending.back();
            pending.pop_back();
            for (const hrcpp::detail::Entry& entry : hrcpp::detail::list(current))
            {
                const std::string name = entry.path.substr(entry.path.rfind('/') + 1);
                if (entry.directory)
                {
                    if (name[0] != '.' && name != "CMakeFiles") pending.push_back(entry.path);
                    continue;
                }
                if (name.find(".so") != std::string::npos || access(entry.path.c_str(), X_OK) != 0) continue;
                unsigned char header[18] = {};
                std::ifstream(entry.path, std::ios::binary).read(reinterpret_cast<char*>(header), sizeof header);
                // An ELF executable: fixed (2) or position independent (3).
                if (std::memcmp(header,
                                "\x7f"
                                "ELF",
                                4) == 0 &&
                    (header[16] == 2 || header[16] == 3))
                    found.push_back(entry.path);
            }
        }
        std::sort(found.begin(), found.end());
        return found;
    }

    // ---- Daemon -------------------------------------------------------------------------------

    // The daemon holds a lock on its pid file for as long as it lives, so a stale file is harmless.
    const char* const PID_FILE = ".hrcpp.pid";

    int stopDaemon()
    {
        const int file = open(PID_FILE, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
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
        const int file = open(PID_FILE, O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
        const int log = open(".hrcpp.log", O_WRONLY | O_CREAT | O_APPEND | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (file < 0 || log < 0 || flock(file, LOCK_EX | LOCK_NB) != 0)
        {
            std::fprintf(stderr, "[hrcpp] cannot start: a daemon already runs here, the directory is read-only, "
                                 "or .hrcpp.pid or .hrcpp.log is a symbolic link\n");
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

    // ---- Replacing code in the running program --------------------------------------------------

    std::string g_Trigger; // touched after a successful build; the helper in the program watches it

    // The helper that patches the program from inside, installed next to the command.
    std::string findHelper()
    {
        char path[4096];
        const ssize_t length = readlink("/proc/self/exe", path, sizeof path - 1);
        if (length <= 0) return "";
        std::string directory(path, static_cast<std::size_t>(length));
        directory.erase(directory.rfind('/'));
        for (const char* place : {"/libhrcpp_agent.so", "/" HRCPP_HELPER_DIR "/libhrcpp_agent.so"})
            if (access((directory + place).c_str(), R_OK) == 0) return directory + place;
        return "";
    }

    // Tells the helper that a build finished, and whether the program has to start over.
    void touchTrigger(bool restart)
    {
        static int builds = 0, restarts = 0;
        restarts += restart;
        // How many restarts so far, so that a later patch cannot hide one. A new size each time.
        std::ofstream(g_Trigger) << restarts << std::string(static_cast<std::size_t>(++builds), '.');
    }

    // Loads the helper into the program only: not into the build command or the command itself.
    pid_t startProgram(const Options& options)
    {
        if (options.objects.empty()) return start(options.program, true);
        std::string objects;
        for (const std::string& directory : options.objects)
            objects += directory + "\n";
        const char* const preload = std::getenv("LD_PRELOAD");
        const std::string before = preload ? preload : "";
        const std::string helper = findHelper();
        setenv("LD_PRELOAD", (before.empty() ? helper : before + ":" + helper).c_str(), 1);
        setenv("HRCPP_OBJECTS", objects.c_str(), 1);
        if (!g_Trigger.empty()) setenv("HRCPP_TRIGGER", g_Trigger.c_str(), 1);
        char directory[4096]; // the helper speaks up about a program from here that it cannot patch
        if (getcwd(directory, sizeof directory)) setenv("HRCPP_PROJECT", directory, 1);
        const pid_t child = start(options.program, true);
        unsetenv("HRCPP_PROJECT");
        if (preload)
            setenv("LD_PRELOAD", before.c_str(), 1);
        else
            unsetenv("LD_PRELOAD");
        unsetenv("HRCPP_OBJECTS");
        unsetenv("HRCPP_TRIGGER");
        return child;
    }

    // ---- Attaching to a running program -------------------------------------------------------

    std::string asCString(const std::string& text) // for gdb to hand to the program
    {
        std::string quoted = "\"";
        for (const char c : text)
            if (c == '\n')
                quoted += "\\n";
            else
                quoted += c == '"' || c == '\\' ? std::string("\\") + c : std::string(1, c);
        return quoted + "\"";
    }

    bool isLoaded(pid_t program, const std::string& library)
    {
        const std::string maps = hrcpp::detail::readFile("/proc/" + std::to_string(program) + "/maps");
        return maps.find(library.substr(library.rfind('/'))) != std::string::npos;
    }

    // The files a patch is made from must be the ones the program was built from.
    bool builtSince(pid_t program, const Options& options)
    {
        char path[4096] = {};
        const std::string exe = "/proc/" + std::to_string(program) + "/exe";
        hrcpp::detail::Stamp linked;
        if (readlink(exe.c_str(), path, sizeof path - 1) <= 0 || !hrcpp::detail::stampOf(path, linked))
            return true; // replaced on disk
        std::vector<std::string> pending = options.objects;
        while (!pending.empty())
        {
            const std::string directory = pending.back();
            pending.pop_back();
            for (const hrcpp::detail::Entry& entry : hrcpp::detail::list(directory))
                if (entry.directory)
                    pending.push_back(entry.path);
                else if (hrcpp::detail::hasExtension(entry.path, ".o") && entry.stamp.modified > linked.modified)
                    return true;
        }
        return false;
    }

    // Has gdb make the program load the helper, set up as if hrcpp had started it.
    bool attachTo(pid_t program, const Options& options)
    {
        const std::string helper = findHelper(), process = std::to_string(program);
        if (isLoaded(program, helper))
        {
            note("error: the program (pid " + process + ") already has the helper: it is being patched");
            return false;
        }
        std::string objects, preload = helper;
        for (const std::string& directory : options.objects)
        {
            char full[PATH_MAX];
            objects += (realpath(directory.c_str(), full) ? full : directory) + "\n";
        }
        const std::string environment = hrcpp::detail::readFile("/proc/" + process + "/environ");
        for (std::size_t i = 0; i < environment.size(); i += std::strlen(&environment[i]) + 1)
            if (environment.compare(i, 11, "LD_PRELOAD=") == 0 && environment[i + 11])
                preload = std::string(&environment[i + 11]) + ":" + helper;

        std::vector<std::string> words = {"gdb", "-p", process, "-batch", "-nx", "-ex", "set unwindonsignal on"};
        const auto call = [&](const std::string& expression) {
            words.push_back("-ex");
            words.push_back("call " + expression);
        };
        // A restart after this finds the helper the same way.
        call("(int)setenv(\"LD_PRELOAD\", " + asCString(preload) + ", 1)");
        call("(int)setenv(\"HRCPP_OBJECTS\", " + asCString(objects) + ", 1)");
        if (!g_Trigger.empty()) call("(int)setenv(\"HRCPP_TRIGGER\", " + asCString(g_Trigger) + ", 1)");
        // shortcut: waits for good if the thread gdb borrows holds the allocator's lock; Ctrl+C then.
        std::vector<std::string> load = words;
        load.push_back("-ex");
        load.push_back("call ((void*(*)(const char*, int))dlopen)(" + asCString(helper) + ", 2)");
        std::vector<std::string> older = words; // before glibc 2.34 a program may not have dlopen
        older.push_back("-ex");
        older.push_back("call ((void*(*)(const char*, int))__libc_dlopen_mode)(" + asCString(helper) + ", 0x80000002)");
        for (const std::vector<std::string>& attempt : {load, older})
        {
            const pid_t gdb = start(attempt);
            if (!gdb) return false;
            while (waitpid(gdb, nullptr, 0) < 0 && errno == EINTR)
            {
            }
            if (isLoaded(program, helper)) return true;
        }
        note("error: cannot attach to pid " + process +
             " (see gdb above); it may need: sudo sysctl kernel.yama.ptrace_scope=0");
        return false;
    }

    // ---- The command ----------------------------------------------------------------------

    // Returns -1 to go on, otherwise the exit status.
    int parseArguments(int argc, char** argv, Options& options, bool& background)
    {
        for (int i = 1; i < argc; ++i)
        {
            const std::string argument = argv[i];
            if (argument == "attach" && i == 1 && i + 1 < argc)
            {
                options.attach = static_cast<pid_t>(std::atoi(argv[++i]));
                if (options.attach <= 1 || kill(options.attach, 0) != 0)
                {
                    std::fprintf(stderr, "[hrcpp] no program with pid %s\n", argv[i]);
                    return 2;
                }
                continue;
            }
            else if (argument == "--")
            {
                options.program.assign(argv + i + 1, argv + argc);
                break;
            }
            const bool hasValue = i + 1 < argc;
            if (argument == "-d")
                background = true;
            else if (hasValue && argument == "-w")
                options.directories.push_back(hrcpp::detail::normalize(argv[++i]));
            else if (hasValue && argument == "-x")
                options.excluded.push_back(argv[++i]);
            else if (hasValue && argument == "-e")
                options.extensions += hrcpp::detail::withDot(argv[++i]) + " ";
            else if (hasValue && argument == "-o")
                options.objects.push_back(hrcpp::detail::normalize(argv[++i]));
            else if (hasValue && argument == "-b")
                options.command = argv[++i];
            else
            {
                const bool help = argument == "-h" || argument == "--help";
                std::fputs(USAGE, help ? stdout : stderr);
                return help ? 0 : 2;
            }
        }
        return -1;
    }

    // Rebuilds and restarts until told to stop.
    int watch(Options options, bool fresh) // the exit status
    {
        pid_t running = 0;
        bool attached = false;
        int status = 0;
        Snapshot built = snapshot(options);
        bool changed = true;
        bool buildChanged = false; // flags or libraries may differ: build all of it and start over
        std::chrono::steady_clock::duration scanTook{};
        while (!stopping)
        {
            if (changed)
            {
                if (!options.command.empty()) note("building: " + options.command);
                const auto started = std::chrono::steady_clock::now();
                // Right after setup, make must rebuild what it built without the patching flags.
                const bool succeeded =
                    build(fresh || buildChanged ? hrcpp::detail::fullRebuild(options.command) : options.command);
                if (succeeded)
                {
                    fresh = false;
                    if (options.program.empty() && !options.objects.empty() && !options.attach)
                    {
                        const std::vector<std::string> programs = findPrograms(options.objects.front());
                        if (programs.size() == 1)
                            options.program = programs;
                        else
                        {
                            std::string names;
                            for (const std::string& program : programs)
                                names += " " + program;
                            note(programs.empty()
                                     ? "error: the build made no program"
                                     : "error: several programs, add run = one of them to .hrcpp:" + names);
                        }
                    }
                    const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - started);
                    if (!options.command.empty()) note("built in " + std::to_string(took.count()) + " ms");
                    // With object files to patch from, a running program is left running.
                    if (options.objects.empty() && running)
                    {
                        note("restarting the program");
                        terminate(running);
                    }
                    if (options.attach && !attached)
                    {
                        if (builtSince(options.attach, options))
                            note("error: the build changed files since the program started: restart it, "
                                 "then attach");
                        else if (attachTo(options.attach, options))
                        {
                            running = options.attach;
                            note("attached to the program (pid " + std::to_string(running) + ")");
                        }
                        attached = true; // one try
                        if (!running)
                        {
                            status = 1;
                            stopping = 1;
                        }
                    }
                    else if (running)
                    {
                        if (!g_Trigger.empty()) touchTrigger(buildChanged);
                    }
                    else if (!options.program.empty() && !stopping)
                    {
                        running = startProgram(options);
                        if (running) note("started the program (pid " + std::to_string(running) + ")");
                    }
                }
                if (succeeded)
                    buildChanged = false;
                else if (!stopping)
                    note("error: build failed (see above), the old code keeps running");
                changed = false;
            }
            const auto wait = hrcpp::detail::scanDelay(scanTook, std::chrono::milliseconds(200));
            napMilliseconds(static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(wait).count()));
            if (running && options.attach && kill(running, 0) != 0)
            {
                running = 0; // not ours to start again
                note("the program exited");
                break;
            }
            if (running && !options.attach && waitpid(running, nullptr, WNOHANG) == running)
            {
                kill(-running, SIGKILL); // leftovers in its group
                running = 0;
                note("program exited, waiting for changes");
            }
            const auto start = std::chrono::steady_clock::now();
            const Snapshot files = snapshot(options);
            scanTook = std::chrono::steady_clock::now() - start;
            if (files == built) continue;
            napMilliseconds(200); // let a save finish
            if (snapshot(options) != files) continue;
            note("changed " + hrcpp::detail::changes(built, files));
            for (const auto& file : files)
            {
                const auto before = built.find(file.first);
                if ((before == built.end() || before->second != file.second) && hrcpp::detail::isBuildFile(file.first))
                    buildChanged = true;
            }
            built = files;
            changed = true;
        }
        // Ctrl+C lets go of a program that is being patched; it keeps running.
        if (running && (options.attach || (interrupted && !options.objects.empty())))
            note("detached: the program (pid " + std::to_string(running) + ") keeps running");
        else
            terminate(running);
        return status;
    }
} // namespace

int main(int argc, char** argv)
{
    if (argc == 2 && std::string(argv[1]) == "stop") return stopDaemon();
    if (argc == 2 && std::string(argv[1]) == "init") return init();

    Options options;
    bool background = false;
    const int status = parseArguments(argc, argv, options, background);
    if (status >= 0) return status;

    // "hrcpp" alone sets a project up the first time.
    bool fresh = false;
    if (argc == 1 || (argc == 2 && background))
    {
        if (!exists(".hrcpp"))
        {
            if (!writeConfig(false)) return 2;
            fresh = true;
        }
    }
    if (options.command.empty() && options.program.empty()) readConfig(options);
    if (options.attach)
    {
        options.program.clear();
        if (options.objects.empty())
        {
            std::fprintf(stderr, "[hrcpp] attach needs object files: run it where .hrcpp has objects = DIR\n");
            return 2;
        }
    }
    if (options.command.empty() && options.program.empty() && !options.attach)
    {
        std::fputs(USAGE, stderr);
        return 2;
    }
    if (options.directories.empty()) options.directories.push_back(".");
    for (const std::string& directory : options.directories)
        if (access(directory.c_str(), R_OK) != 0)
        {
            std::fprintf(stderr, "[hrcpp] cannot watch %s\n", directory.c_str());
            return 2;
        }

    if (!options.objects.empty())
    {
        if (findHelper().empty())
        {
            std::fprintf(stderr, "[hrcpp] libhrcpp_agent.so is missing: reinstall hrcpp\n");
            return 2;
        }
        if (!options.command.empty())
        {
            const char* temp = std::getenv("TMPDIR");
            std::string name = std::string(temp && *temp ? temp : "/tmp") + "/hrcpp-trigger-XXXXXX";
            const int file = mkstemp(&name[0]);
            if (file < 0) return 2;
            close(file);
            g_Trigger = name;
        }
    }

    // Before daemonize(), so a "stop" right after start is not lost.
    signal(SIGINT, stop);
    signal(SIGTERM, stop);
    signal(SIGHUP, stop);
    if (background) daemonize();
    signal(SIGPIPE, SIG_IGN); // the program may stop reading
    signal(SIGTTIN, SIG_IGN); // "hrcpp &": reading fails instead of stopping hrcpp
    std::thread(forwardInput).detach();
    const int exitStatus = watch(options, fresh);
    if (!g_Trigger.empty()) unlink(g_Trigger.c_str());
    return exitStatus;
}

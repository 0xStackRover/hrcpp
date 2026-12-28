// hrcpp: hot reload C++ code. Single header, C++11 and later, Linux.
//
// In exactly one .cpp of your program:
//     #define HRCPP_IMPLEMENTATION
//     #include "hrcpp.h"
// Code to be reloaded marks its entry points with HR_EXPORT and needs no include.
//
// Optional: #define HRCPP_COMPILER "g++-14" next to HRCPP_IMPLEMENTATION.
//
// Layout: the public class, then behind HRCPP_IMPLEMENTATION:
//     detail: files, processes, ELF symbols, code patching
//     HotReloader: settings, watching, building, loading, patching
// Design decisions are in docs/adr, coding rules in docs/CONVENTIONS.md.
#ifndef HRCPP_H
#define HRCPP_H

#ifndef __linux__
    #error "hrcpp supports Linux only"
#endif

#ifndef HR_EXPORT
    #define HR_EXPORT extern "C" __attribute__((visibility("default")))
#endif

#include <chrono>
#include <cstdint>
#include <functional>
#include <future>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace hrcpp
{
    namespace detail
    {
        // Enough to notice that a file changed.
        struct Stamp
        {
            std::uint64_t modified; // nanoseconds
            std::uint64_t size;
        };
        inline bool operator==(const Stamp& a, const Stamp& b)
        {
            return a.modified == b.modified && a.size == b.size;
        }
        inline bool operator!=(const Stamp& a, const Stamp& b)
        {
            return !(a == b);
        }
    } // namespace detail

    namespace detail
    {
        // What a .hrcpp file holds. The command and the library read the same one.
        struct Config
        {
            std::vector<std::string> watch, excluded, extensions, objects;
            std::string build, run;
        };
        struct ProgramTypes; // what the running program was built from

        struct Replaced // the old code of a function that a patch changed
        {
            std::uintptr_t address;
            std::size_t size;
            std::string name;
        };
    } // namespace detail

    // Compiles the watched sources into one shared library and reloads it on change.
    // Use one instance per module, from one thread. Keep long-lived state in the host:
    // globals, pointers and vtables that belong to a module die when it is replaced.
    class HotReloader
    {
      public:
        HotReloader(); // throws if the build directory cannot be created
        ~HotReloader();
        HotReloader(const HotReloader&) = delete;
        HotReloader& operator=(const HotReloader&) = delete;

        void addSourceDirectory(const std::string& directory, bool recursive = true);
        void removeSourceDirectory(const std::string& directory);
        void addIncludeDirectory(const std::string& directory);
        void removeIncludeDirectory(const std::string& directory);

        // Options are written verbatim into the compiler's response file; quote paths with spaces.
        // They come after the defaults, so e.g. "-std=c++23" or "-O2" overrides them.
        void addCompileOption(const std::string& option);
        void removeCompileOption(const std::string& option);
        // For the link step only: "-L/path", "-lfoo", a prebuilt .a or .so.
        void addLinkOption(const std::string& option);
        void removeLinkOption(const std::string& option);
        // Files compiled at once. Defaults to the number of cores.
        void setJobs(unsigned jobs);
        // Defaults to the kind of compiler that built your program, found on PATH.
        // May include a launcher, e.g. "ccache g++".
        void setCompiler(const std::string& compiler);

        // Function patching (x86-64): update() relinks only the recompiled files and redirects the
        // old functions to them. Non-static globals keep their values and old function pointers
        // stay valid. Call before the first build(), which still loads the whole module.
        // No other thread may be running module code during update(). Returns false if unsupported.
        bool setPatching(bool enabled);

        // Use your own build (CMake, Ninja, cargo, zig...) instead of compiling here. The command
        // runs with sh and must write a shared library with C symbols to `library`. For large
        // projects and other compiled languages. Compile options and patching do not apply.
        void setBuildCommand(const std::string& command, const std::string& library);
        // With patchProgram(): run `command` when a source changes. It builds as it always does.
        void setBuildCommand(const std::string& command);

        // Replace changed functions in THIS running program (x86-64). Your build tool compiles;
        // hrcpp links the object files it rebuilt under `objectDirectory` and redirects the old
        // functions to the new ones. Globals keep their values. Build the program with
        // -fPIC -fpatchable-function-entry=16 -fno-inline -fsemantic-interposition, link with -rdynamic.
        // Other threads are paused while code is rewritten.
        void patchProgram(const std::string& objectDirectory);
        // Reads watch, exclude, extension, objects and build from a .hrcpp file.
        bool loadConfig(const std::string& path = ".hrcpp");
        // Also watch files with this extension, e.g. ".rs". C and C++ are always watched.
        void addWatchExtension(const std::string& extension);

        // Runs after new code is loaded and before the old code is unloaded.
        void onReload(std::function<void(HotReloader&)> callback);

        // Compiles and loads the whole module now, resetting its globals. Blocks.
        // On failure the previous code stays loaded.
        bool build();
        // Call every frame. Watches and compiles in the background; returns true when new code
        // was swapped in. Only changed files, and files including changed headers, are recompiled.
        bool update();

        // nullptr if nothing is loaded or the name is missing. Look up again after every reload.
        void* symbol(const char* name) const;
        template <typename Signature> Signature* function(const char* name) const
        {
            return reinterpret_cast<Signature*>(symbol(name));
        }

        int version() const { return m_Version; }            // successful loads so far
        int compiledFiles() const { return m_Compiled; }     // files the last build had to compile
        const std::string& error() const { return m_Error; } // empty after a successful load

      private:
        using Snapshot = std::map<std::string, detail::Stamp>; // by path

        struct ScanResult
        {
            Snapshot files;
            std::chrono::steady_clock::duration took;
        };
        struct SourceDirectory
        {
            std::string path;
            bool recursive;
        };
        struct BuildResult
        {
            bool ok;
            std::string library; // empty: nothing to load
            std::string log;
            int compiled;
            bool patch;          // the library holds only the recompiled files
            bool patchable;      // built so that a later patch can be applied to it
            Snapshot objects;    // patchProgram: the object files this covers
            std::string restart; // patchProgram: why this change cannot be patched in
            // patchProgram: the types the patch brings, known once it is in.
            std::map<std::string, std::set<std::string>> types;
            std::set<int> targets; // patchProgram: the binaries whose functions it replaces
            std::map<std::string, std::map<std::string, std::size_t>> starts; // of the objects it brings
            std::set<std::string> changed;                                    // functions whose code is not what it was
            std::set<std::string> kept;                                       // functions a patch leaves alone
        };
        struct Object
        {
            std::string path;
            Snapshot dependencies; // empty: compile again
            bool loaded;           // false until a library containing it is running
        };
        struct Cache // used only by the one build that is running
        {
            std::map<std::string, Object> objects; // by source
            std::string flags;
            int created = 0;
        };
        struct CompileJob
        {
            std::vector<std::string> compiler;
            Snapshot files;          // as scanned before this build
            std::string flags;       // response file lines shared by compile and link
            std::string linkOptions; // response file lines for the link only
            std::string directory;
            std::string name;
            unsigned jobs;
            bool patchable;
            bool patch;
        };
        struct CodeRange // a function or variable of a loaded library
        {
            std::uintptr_t address;
            std::size_t size;
            bool patchable; // a function that starts with room for a jump
            int module;     // patchProgram: which of the program's binaries it belongs to
        };
        struct LoadedModule // the program, or a library it has loaded
        {
            std::string path; // as the loader names it
            std::uintptr_t base;
            std::string file;
            std::uint64_t inode; // of the file that is mapped
            int id;
            bool ours; // built for patching
            bool late; // opened by the program after it started: a plugin
        };
        struct LoadedPatch
        {
            void* handle;
            std::string library;
        };

        // Watching
        static Snapshot scan(const std::vector<SourceDirectory>& sources, const std::vector<std::string>& includes,
                             const std::string& extensions, const std::vector<std::string>& excluded);
        static Snapshot scanObjects(const std::vector<std::string>& directories);
        void startScan();

        // patchProgram
        bool attach();
        bool updateProgram();
        std::future<BuildResult> startProgramPatch(bool runBuildCommand, bool restartAfter = false);
        bool binariesChanged();
        bool restartProgram();

        // Building, on a background thread
        std::future<BuildResult> startBuild(const Snapshot& files, bool patch);
        std::future<BuildResult> startBuildCommand(const std::string& base);
        CompileJob makeCompileJob(const Snapshot& files, bool patch) const;
        std::string compileFlags() const;
        static BuildResult compileAndLink(const CompileJob& job, Cache& cache);
        static std::vector<std::pair<std::string, Object*>> findStaleObjects(const CompileJob& job, Cache& cache);
        static std::string compileObjects(const CompileJob& job,
                                          const std::vector<std::pair<std::string, Object*>>& stale);
        static void compileObject(const CompileJob& job, const std::string& source, Object& object, std::string& error);
        static bool link(const CompileJob& job, const Cache& cache, const std::string& library, std::string& log);

        // Loading, on the caller's thread
        bool load(const BuildResult& result);
        bool swapModule(const BuildResult& result);
        bool applyPatch(const std::string& library, const std::set<int>& targets, const std::set<std::string>& changed,
                        const std::set<std::string>& kept);
        void refreshModules();
        std::size_t addModules(bool late);
        void forgetModule(int id);
        void announceReload();
        bool fail(const std::string& message);
        static void closePatches(std::vector<LoadedPatch>& patches);
        void unload();

        // Settings
        std::vector<SourceDirectory> m_SourceDirectories;
        std::vector<std::string> m_IncludeDirectories;
        std::vector<std::string> m_CompileOptions;
        std::vector<std::string> m_LinkOptions;
        unsigned m_Jobs = 0;
        std::string m_Compiler;
        std::string m_BuildCommand;
        std::string m_BuildOutput;
        std::string m_Extensions = " "; // extra ones, space separated
        std::vector<std::string> m_Excluded;
        std::vector<std::string> m_ObjectDirectories; // not empty: patchProgram mode
        std::function<void(HotReloader&)> m_OnReload;
        bool m_Patching = false;

        // What is loaded
        std::string m_BuildDirectory;
        std::string m_LibraryPath;
        void* m_Library = nullptr;
        bool m_Patchable = false; // the running module accepts patches
        std::vector<LoadedPatch> m_Patches;
        std::map<std::string, std::vector<CodeRange>> m_Functions;         // every copy, oldest first
        std::map<std::string, CodeRange> m_Data;                           // the copy in use
        std::vector<std::pair<std::uintptr_t, std::string>> m_Overwritten; // code to put back
        std::set<std::string> m_Ambiguous; // patchProgram: names two functions of one binary share
        // patchProgram: what is loaded now, and which binaries define each global name
        std::vector<LoadedModule> m_Modules;
        std::map<std::string, std::set<int>> m_Strong;
        std::uint64_t m_ModulesSeen = 0; // the loader's count of opens and closes
        std::set<int> m_Closed;          // binaries whose types are no longer wanted
        int m_LastModule = 0;

        int m_Builds = 0;
        int m_Version = 0;
        int m_Compiled = 0;
        std::string m_Error;

        // patchProgram
        bool m_Attached = false;
        std::string m_Trigger;       // set by the hrcpp command, which then does the building
        detail::Stamp m_TriggerSeen; // zero until the first build
        Snapshot m_Applied;          // object files as in the running code
        Snapshot m_Objects;          // as last scanned
        std::chrono::steady_clock::time_point m_ObjectsSince;
        std::chrono::steady_clock::time_point m_PatchStarted;
        std::string m_StartDirectory;                        // where to restart it, wherever it has moved to
        std::string m_Program;                               // the file this process was started from
        std::map<std::string, detail::Stamp> m_Binaries;     // it and its libraries, as last seen
        std::shared_ptr<std::shared_future<void>> m_Reading; // of the running program's types
        std::shared_ptr<detail::ProgramTypes> m_Types;       // filled by m_Reading, then added to
        bool m_AttachFailed = false;
        int m_RestartsSeen = 0;      // of those the hrcpp command has asked for
        std::string m_RestartReason; // set: restart once the program is rebuilt
        std::chrono::steady_clock::time_point m_RestartSince;
        std::vector<detail::Replaced> m_Replaced; // old code of changed functions, until looked at
        std::chrono::steady_clock::time_point m_ReplacedCheck;
        bool m_ExpectRelink = false;

        // Watching and building
        Snapshot m_Built; // the files of the last build
        Snapshot m_Seen;  // the files of the last scan
        std::chrono::steady_clock::time_point m_NextScan;
        std::future<ScanResult> m_Scan;
        Cache m_Cache;
        std::future<BuildResult> m_Pending;
    };
} // namespace hrcpp
#endif // HRCPP_H

#if defined(HRCPP_IMPLEMENTATION) && !defined(HRCPP_IMPLEMENTATION_DONE)
#define HRCPP_IMPLEMENTATION_DONE

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <thread>

#include <cxxabi.h>
#include <dirent.h>
#include <dlfcn.h>
#include <elf.h>
#include <fcntl.h>
#include <link.h>
#include <signal.h>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>
#include <unwind.h>

extern char** environ;

#ifndef HRCPP_COMPILER
    #ifdef __clang__
        #define HRCPP_COMPILER "clang++"
    #else
        #define HRCPP_COMPILER "g++"
    #endif
#endif

namespace hrcpp
{
    namespace detail
    {
        struct Entry
        {
            std::string path;
            bool directory;
            Stamp stamp;
        };

        inline std::string normalize(std::string path) // drop trailing slashes
        {
            while (path.size() > 1 && path[path.size() - 1] == '/')
                path.erase(path.size() - 1);
            return path;
        }

        inline Stamp stampFrom(const struct stat& info)
        {
            const std::uint64_t seconds = std::uint64_t(info.st_mtim.tv_sec);
            return {seconds * 1000000000u + std::uint64_t(info.st_mtim.tv_nsec), std::uint64_t(info.st_size)};
        }

        inline std::vector<Entry> list(const std::string& directory)
        {
            std::vector<Entry> entries;
            DIR* handle = opendir(directory.c_str());
            if (!handle) return entries;
            while (dirent* item = readdir(handle))
            {
                const std::string name = item->d_name;
                if (name == "." || name == "..") continue;
                const std::string path = directory + "/" + name;
                struct stat info;
                if (lstat(path.c_str(), &info) != 0) continue; // vanished mid-scan
                // Follow links to files but not to directories, which can loop.
                if (S_ISLNK(info.st_mode) && (stat(path.c_str(), &info) != 0 || S_ISDIR(info.st_mode))) continue;
                entries.push_back({path, S_ISDIR(info.st_mode), stampFrom(info)});
            }
            closedir(handle);
            return entries;
        }

        inline std::string makeBuildDirectory()
        {
            // mkdtemp: private to this user, so nobody can plant a library we would load.
            const char* temp = std::getenv("TMPDIR");
            std::string name = normalize(temp && *temp ? temp : "/tmp") + "/hrcpp-XXXXXX";
            if (!mkdtemp(&name[0]))
            {
#ifdef __cpp_exceptions
                throw std::runtime_error("hrcpp: cannot create build directory " + name);
#else
                std::fprintf(stderr, "hrcpp: cannot create build directory %s\n", name.c_str());
                std::abort();
#endif
            }
            return name;
        }

        // Removes links themselves, never what they point to.
        inline void removeTree(const std::string& directory)
        {
            DIR* handle = opendir(directory.c_str());
            if (!handle) return;
            while (dirent* item = readdir(handle))
            {
                const std::string name = item->d_name;
                if (name == "." || name == "..") continue;
                const std::string path = directory + "/" + name;
                struct stat info;
                if (lstat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode))
                    removeTree(path);
                else
                    std::remove(path.c_str());
            }
            closedir(handle);
            rmdir(directory.c_str());
        }

        inline std::string quote(const std::string& text) // for a compiler response file
        {
            std::string quoted = "\"";
            for (char c : text)
            {
                if (c == '"' || c == '\\') quoted += '\\';
                quoted += c;
            }
            return quoted + '"';
        }

        inline bool hasExtension(const std::string& path, const char* list) // list like " .h .hpp "
        {
            const std::size_t dot = path.find_last_of("./");
            if (dot == std::string::npos || path[dot] != '.') return false;
            return std::string(list).find(" " + path.substr(dot) + " ") != std::string::npos;
        }

        // "rs" and ".rs" both mean the extension ".rs".
        inline std::string withDot(const std::string& extension)
        {
            return extension.empty() || extension[0] == '.' ? extension : "." + extension;
        }

        // Build trees hold generated sources, which would retrigger the build.
        inline bool isBuildTree(const std::string& directory)
        {
            return access((directory + "/CMakeCache.txt").c_str(), F_OK) == 0 ||
                   access((directory + "/CACHEDIR.TAG").c_str(), F_OK) == 0; // e.g. cargo's target/
        }

        inline bool isSource(const std::string& path)
        {
            return hasExtension(path, " .cpp .cc .cxx ");
        }
        inline bool isHeader(const std::string& path)
        {
            return hasExtension(path, " .h .hpp .hh .hxx .inl .ipp ");
        }

        inline bool isBuildFile(const std::string& path)
        {
            const std::string name = path.substr(path.rfind('/') + 1);
            return name == "CMakeLists.txt" || name == "CMakePresets.json" || name == "CMakeUserPresets.json" ||
                   name == "Makefile" || name == "makefile" || name == "GNUmakefile" || hasExtension(path, " .cmake ");
        }

        // make does not notice new flags or libraries by itself.
        inline std::string fullRebuild(const std::string& command)
        {
            return command.compare(0, 5, "make ") == 0 ? command + " -B" : command;
        }

        inline void erase(std::vector<std::string>& values, const std::string& value)
        {
            for (std::size_t i = values.size(); i-- > 0;)
                if (values[i] == value) values.erase(values.begin() + i);
        }

        inline bool stampOf(const std::string& path, Stamp& stamp)
        {
            struct stat info;
            if (stat(path.c_str(), &info) != 0) return false;
            stamp = stampFrom(info);
            return true;
        }

        // Red for errors, yellow for changes, green for results. None for other lines.
        inline const char* colorOf(const std::string& message)
        {
            const auto starts = [&message](const char* word) {
                return message.compare(0, std::strlen(word), word) == 0;
            };
            if (starts("error")) return "\033[31m";
            if (starts("changed") || starts("rebuilt") || starts("restarting")) return "\033[33m";
            if (starts("patched") || starts("built in") || starts("attached") || starts("started")) return "\033[32m";
            return "";
        }

        // One line per event, with the time of day: "[hrcpp 13:45:02.120] changed src/game.cpp".
        // Colored only on a terminal, so that log files stay plain; NO_COLOR turns it off.
        inline void note(const std::string& message)
        {
            timespec now = {};
            clock_gettime(CLOCK_REALTIME, &now);
            tm local = {};
            localtime_r(&now.tv_sec, &local);
            char time[16] = {};
            std::strftime(time, sizeof time, "%H:%M:%S", &local);
            const char* noColor = std::getenv("NO_COLOR");
            const char* color = isatty(2) && !(noColor && *noColor) ? colorOf(message) : "";
            std::fprintf(stderr, "%s[hrcpp %s.%03d] %s%s\n", color, time, static_cast<int>(now.tv_nsec / 1000000),
                         message.c_str(), *color ? "\033[0m" : "");
        }

        // The files that differ between two snapshots, for the log: "game.cpp, b.h and 3 more".
        template <typename Snapshot> std::string changes(const Snapshot& before, const Snapshot& after)
        {
            std::vector<std::string> names;
            for (const auto& file : after)
            {
                const auto old = before.find(file.first);
                if (old == before.end() || old->second != file.second) names.push_back(file.first);
            }
            for (const auto& file : before)
                if (!after.count(file.first)) names.push_back(file.first + " (removed)");
            std::string text;
            for (std::size_t i = 0; i < names.size() && i < 3; ++i)
                text += (i ? ", " : "") + names[i];
            if (names.size() > 3) text += " and " + std::to_string(names.size() - 3) + " more";
            return text;
        }

        inline std::string readBinary(const std::string& path)
        {
            std::ifstream stream(path, std::ios::binary);
            std::ostringstream bytes;
            bytes << stream.rdbuf();
            return bytes.str();
        }

        inline std::string readFile(const std::string& path)
        {
            std::ostringstream text;
            text << std::ifstream(path).rdbuf();
            return text.str();
        }

        // Prerequisites from a compiler-written Makefile rule: "object: a.cpp dir\ x/b.h \"
        inline std::vector<std::string> parseDependencies(const std::string& rule)
        {
            std::vector<std::string> paths;
            std::string word;
            bool pastTarget = false;
            for (std::size_t i = 0; i <= rule.size(); ++i)
            {
                const char c = i < rule.size() ? rule[i] : '\n';
                const char next = i + 1 < rule.size() ? rule[i + 1] : '\0';
                if (c == '\\' && (next == ' ' || next == '#'))
                    word += rule[++i];
                else if (c == '$' && next == '$')
                    word += rule[++i];
                else if (c == '\\' && next == '\n')
                    continue;
                else if (c == ' ' || c == '\n')
                {
                    if (word.empty()) continue;
                    if (pastTarget)
                        paths.push_back(word);
                    else
                        pastTarget = word[word.size() - 1] == ':';
                    word.clear();
                }
                else
                    word += c;
            }
            return paths;
        }

        // Runs a program with its output in log, and waits for it. A host that ignores SIGCHLD, or
        // reaps every child itself, takes the exit status away: then a shell writes it to a file.
        inline bool execute(std::vector<std::string> words, const std::string& log)
        {
            struct sigaction current;
            const bool statusMayBeLost = sigaction(SIGCHLD, nullptr, &current) != 0 ||
                                         (current.sa_flags & SA_NOCLDWAIT) || current.sa_handler != SIG_DFL;
            const std::string statusFile = log + ".status";
            if (statusMayBeLost)
            {
                std::remove(statusFile.c_str());
                // The words are passed as arguments, so the shell does not interpret them.
                words.insert(words.begin(), {"/bin/sh", "-c", "\"$@\"; echo $? > \"$0\"", statusFile});
            }
            std::vector<char*> argv;
            for (std::string& word : words)
                argv.push_back(&word[0]);
            argv.push_back(nullptr);

            posix_spawn_file_actions_t actions;
            posix_spawn_file_actions_init(&actions);
            posix_spawn_file_actions_addopen(&actions, 1, log.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
            posix_spawn_file_actions_adddup2(&actions, 1, 2);
            // An ignored signal is inherited, and compilers need to wait for their own children.
            sigset_t defaults;
            sigemptyset(&defaults);
            sigaddset(&defaults, SIGCHLD);
            posix_spawnattr_t attributes;
            posix_spawnattr_init(&attributes);
            posix_spawnattr_setsigdefault(&attributes, &defaults);
            posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSIGDEF);
            pid_t child = 0;
            const int error = posix_spawnp(&child, argv[0], &actions, &attributes, argv.data(), environ);
            posix_spawnattr_destroy(&attributes);
            posix_spawn_file_actions_destroy(&actions);
            if (error != 0)
            {
                std::ofstream(log) << "cannot run " << words[0] << '\n';
                return false;
            }
            int status = 0;
            pid_t waited;
            do
                waited = waitpid(child, &status, 0);
            while (waited != child && errno == EINTR); // the host's own signals must not fail a build
            if (!statusMayBeLost) return waited == child && WIFEXITED(status) && WEXITSTATUS(status) == 0;
            const bool succeeded = readFile(statusFile) == "0\n";
            std::remove(statusFile.c_str());
            return succeeded;
        }

#ifdef __x86_64__
        struct Symbol
        {
            std::string key; // name, or "file\nname" for a file-local function
            std::uint64_t value;
            std::uint64_t size;
            bool function;
            bool writable; // data that a constructor could overwrite
            bool strong;   // global and not weak: meant to be defined once
        };

        // How many sections a file has, and which holds their names. A large object file has more than
        // the header can say, and keeps both numbers in the first section header.
        inline std::size_t sectionCount(const Elf64_Ehdr& header, const Elf64_Shdr& first)
        {
            return header.e_shnum ? header.e_shnum : static_cast<std::size_t>(first.sh_size);
        }
        inline std::size_t sectionNameTable(const Elf64_Ehdr& header, const Elf64_Shdr& first)
        {
            return header.e_shstrndx == SHN_XINDEX ? first.sh_link : header.e_shstrndx;
        }

        // False for a file cut short, such as one a linker is still writing. `names` is the section
        // that holds the sections' names.
        inline bool readSections(const std::string& file, const Elf64_Ehdr& header, std::vector<Elf64_Shdr>& sections,
                                 std::size_t& names)
        {
            Elf64_Shdr first;
            if (header.e_shoff > file.size() || file.size() - header.e_shoff < sizeof first) return false;
            std::memcpy(&first, file.data() + header.e_shoff, sizeof first);
            const std::size_t count = sectionCount(header, first);
            names = sectionNameTable(header, first);
            if (count > (file.size() - header.e_shoff) / sizeof first || names >= count) return false;
            sections.resize(count);
            std::memcpy(sections.data(), file.data() + header.e_shoff, count * sizeof first);
            for (const Elf64_Shdr& section : sections)
                if (section.sh_link >= count ||
                    (section.sh_type != SHT_NOBITS &&
                     (section.sh_offset > file.size() || section.sh_size > file.size() - section.sh_offset)))
                    return false;
            return true;
        }

        // Defined functions and global data of a library this process just linked.
        inline std::vector<Symbol> readSymbols(const std::string& path, std::set<std::string>* sources = nullptr,
                                               std::set<std::string>* undefined = nullptr)
        {
            const std::string file = readBinary(path);
            std::vector<Symbol> symbols;
            Elf64_Ehdr header;
            if (file.size() < sizeof header) return symbols;
            std::memcpy(&header, file.data(), sizeof header);
            std::vector<Elf64_Shdr> sections;
            std::size_t nameTable = 0;
            if (!readSections(file, header, sections, nameTable)) return symbols;
            const char* sectionNames = file.data() + sections[nameTable].sh_offset;

            for (const Elf64_Shdr& table : sections)
            {
                if (table.sh_type != SHT_SYMTAB) continue;
                const char* names = file.data() + sections[table.sh_link].sh_offset;
                std::string source;
                for (std::size_t i = 0; i < table.sh_size / sizeof(Elf64_Sym); ++i)
                {
                    Elf64_Sym symbol;
                    std::memcpy(&symbol, file.data() + table.sh_offset + i * sizeof symbol, sizeof symbol);
                    const int type = ELF64_ST_TYPE(symbol.st_info);
                    const bool local = ELF64_ST_BIND(symbol.st_info) == STB_LOCAL;
                    const std::string name = names + symbol.st_name;
                    if (type == STT_FILE)
                    {
                        source = name;
                        if (sources) sources->insert(name.substr(name.rfind('/') + 1));
                    }
                    if (undefined && symbol.st_shndx == SHN_UNDEF && !name.empty()) undefined->insert(name);
                    if (symbol.st_shndx == SHN_UNDEF || symbol.st_shndx >= sections.size()) continue;
                    // Weak ones, such as inline functions and vtables, are meant to be in many places.
                    const bool strong = ELF64_ST_BIND(symbol.st_info) == STB_GLOBAL;
                    if (type == STT_FUNC)
                    {
                        // Local functions only from our sources, never the C runtime's own.
                        if (local && !isSource(source)) continue;
                        symbols.push_back({local ? source + "\n" + name : name, symbol.st_value, symbol.st_size, true,
                                           false, strong});
                    }
                    else if (type == STT_OBJECT && !local)
                    {
                        const std::string section = sectionNames + sections[symbol.st_shndx].sh_name;
                        const bool writable = (sections[symbol.st_shndx].sh_flags & SHF_WRITE) &&
                                              section.compare(0, 12, ".data.rel.ro") != 0;
                        symbols.push_back({name, symbol.st_value, symbol.st_size, false, writable, strong});
                    }
                }
            }
            return symbols;
        }

        inline std::uintptr_t loadAddress(void* library)
        {
            link_map* map = nullptr;
            return dlinfo(library, RTLD_DI_LINKMAP, &map) == 0 ? map->l_addr : 0;
        }

        using Overwritten = std::vector<std::pair<std::uintptr_t, std::string>>; // address, original bytes

        enum
        {
            JumpSize = 14
        };

        inline std::size_t entryOffset(std::uintptr_t function, std::size_t size) // past endbr64
        {
            const char* code = reinterpret_cast<const char*>(function);
            return size >= 4 && std::memcmp(code, "\xf3\x0f\x1e\xfa", 4) == 0 ? 4 : 0;
        }

        // True when the function starts with the no-ops of -fpatchable-function-entry=16.
        // Bytes of the no-op instruction at `code`, or 0 when it is something else.
        inline std::size_t nopLength(const unsigned char* code)
        {
            std::size_t i = 0;
            while (i < 14 && (code[i] == 0x66 || code[i] == 0x2e))
                ++i;
            if (code[i] == 0x90) return i + 1;
            if (code[i] != 0x0f || code[i + 1] != 0x1f) return 0;
            const unsigned mode = code[i + 2] >> 6, base = code[i + 2] & 7u;
            std::size_t length = i + 3;
            if (mode != 3 && base == 4) ++length;
            if (mode == 1) length += 1;
            if (mode == 2 || (mode == 0 && base == 5)) length += 4;
            return length;
        }

        // True when the function starts with the no-ops of -fpatchable-function-entry=16. A single
        // no-op is not enough: hand-written system code has those, and must not be taken for ours.
        inline bool hasRoomForJump(std::uintptr_t function, std::size_t size)
        {
            const std::size_t skip = entryOffset(function, size);
            if (size < skip + JumpSize) return false;
            const unsigned char* code = reinterpret_cast<const unsigned char*>(function + skip);
            std::size_t room = 0;
            while (room < JumpSize)
            {
                const std::size_t length = nopLength(code + room);
                if (!length) return false;
                room += length;
            }
            return true;
        }

        struct Write
        {
            std::uintptr_t address;
            unsigned char bytes[JumpSize];
        };

        // Adds the write that makes `function` jump to `target`.
        inline void planRedirect(std::uintptr_t function, std::size_t size, std::uintptr_t target,
                                 std::vector<Write>& writes)
        {
            Write write = {function + entryOffset(function, size), {0xff, 0x25, 0, 0, 0, 0}}; // jmp [rip+0]
            std::memcpy(write.bytes + 6, &target, sizeof target);
            writes.push_back(write);
        }

        inline bool writeCode(std::uintptr_t address, const void* bytes, std::size_t count)
        {
            const std::uintptr_t page = static_cast<std::uintptr_t>(sysconf(_SC_PAGESIZE));
            const std::uintptr_t start = address & ~(page - 1);
            void* memory = reinterpret_cast<void*>(start);
            if (mprotect(memory, address + count - start, PROT_READ | PROT_WRITE | PROT_EXEC) != 0) return false;
            std::memcpy(reinterpret_cast<void*>(address), bytes, count);
            return mprotect(memory, address + count - start, PROT_READ | PROT_EXEC) == 0;
        }

        // Holding the other threads still. Only async-signal-safe calls and no allocation happen
        // while they are held: one of them may own the allocator's lock.
        struct PauseState
        {
            enum
            {
                Most = 1024
            };
            std::atomic<bool> hold;
            std::atomic<int> parked, resumed;
            std::atomic<std::uintptr_t> at[Most]; // where each was stopped
        };

        inline PauseState& pauseState()
        {
            static PauseState state;
            return state;
        }

        // Not instrumented: it runs where ThreadSanitizer does not expect a signal handler.
        __attribute__((no_sanitize_thread)) inline void parkThread(int, siginfo_t*, void* context)
        {
            const int saved = errno;
            PauseState& state = pauseState();
            const int slot = state.parked.fetch_add(1);
            if (slot < PauseState::Most)
                state.at[slot] =
                    static_cast<std::uintptr_t>(static_cast<ucontext_t*>(context)->uc_mcontext.gregs[REG_RIP]);
            const timespec moment = {0, 100000};
            while (state.hold)
                nanosleep(&moment, nullptr);
            state.resumed.fetch_add(1);
            errno = saved;
        }

        // ThreadSanitizer's own thread blocks every signal and never runs the program's code. A
        // thread of the program that does so under it is left running too.
        inline bool blocksEverything(pid_t thread)
        {
            char path[64] = "/proc/self/task/", text[4096];
            char digits[16];
            int length = 0;
            std::size_t at = std::strlen(path);
            for (pid_t left = thread; left > 0; left /= 10)
                digits[length++] = static_cast<char>('0' + left % 10);
            while (length > 0)
                path[at++] = digits[--length];
            std::memcpy(path + at, "/status", sizeof "/status");
            const int file = open(path, O_RDONLY | O_CLOEXEC);
            if (file < 0) return false;
            const ssize_t got = read(file, text, sizeof text - 1);
            close(file);
            if (got <= 0) return false;
            text[got] = '\0';
            const char* const line = std::strstr(text, "SigBlk:");
            const unsigned long long most = 0x3ffbfeff; // 1 to 30, but for the two nobody can block
            return line && (std::strtoull(line + 7, nullptr, 16) & most) == most;
        }

        // libc's own, not a sanitizer's: ThreadSanitizer holds a signal back until the thread next
        // calls something it watches, which a thread that is waiting or computing may never do.
        inline void libcSigaction(int signal, const struct sigaction* action)
        {
            static const auto install = reinterpret_cast<decltype(&sigaction)>(dlsym(RTLD_NEXT, "sigaction"));
            (install ? install : &sigaction)(signal, action, nullptr);
        }

        // Signals every other thread and waits until all are parked. Returns how many were signalled,
        // or -1 if one did not stop. Always follow with resumeThreads().
        inline int pauseThreads(int& signalled)
        {
            PauseState& state = pauseState();
            const int signal = SIGRTMAX - 3;
            struct sigaction action = {};
            action.sa_sigaction = parkThread;
            action.sa_flags = SA_SIGINFO | SA_RESTART;
            libcSigaction(signal, &action);
            state.parked = 0;
            state.resumed = 0;
            state.hold = true;
            signalled = 0;
            static const bool sanitized = dlsym(RTLD_DEFAULT, "__tsan_func_entry") != nullptr;

            const pid_t process = getpid(), self = static_cast<pid_t>(syscall(SYS_gettid));
            pid_t seen[PauseState::Most];
            const timespec moment = {0, 100000};
            bool found = true;
            while (found) // until a pass finds no new thread
            {
                found = false;
                const int directory = open("/proc/self/task", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
                if (directory < 0) return -1;
                alignas(8) char buffer[4096];
                for (long got; (got = syscall(SYS_getdents64, directory, buffer, sizeof buffer)) > 0;)
                    for (long offset = 0; offset < got;)
                    {
                        unsigned short length; // struct linux_dirent64
                        std::memcpy(&length, buffer + offset + 16, sizeof length);
                        const pid_t thread = static_cast<pid_t>(std::atoi(buffer + offset + 19));
                        offset += length;
                        bool known = thread <= 0 || thread == self;
                        for (int i = 0; i < signalled; ++i)
                            known = known || seen[i] == thread;
                        if (known || signalled == PauseState::Most) continue;
                        if (sanitized && blocksEverything(thread)) continue;
                        if (syscall(SYS_tgkill, process, thread, signal) != 0) continue; // just ended
                        seen[signalled++] = thread;
                        found = true;
                    }
                close(directory);
                for (int waited = 0; state.parked < signalled; ++waited)
                {
                    if (waited > 5000) return -1; // blocked the signal
                    nanosleep(&moment, nullptr);
                }
            }
            return signalled;
        }

        inline void resumeThreads()
        {
            PauseState& state = pauseState();
            state.hold = false;
            const timespec moment = {0, 100000};
            for (int waited = 0; state.resumed < state.parked && waited < 10000; ++waited)
                nanosleep(&moment, nullptr);
        }

        struct StackSearch
        {
            const std::vector<Replaced>* replaced;
            std::atomic<int> found; // index, or -1
            std::atomic<bool> answered;
        };

        inline StackSearch& stackSearch()
        {
            static StackSearch search;
            return search;
        }

        inline _Unwind_Reason_Code searchFrame(_Unwind_Context* context, void*)
        {
            StackSearch& search = stackSearch();
            const std::uintptr_t at = static_cast<std::uintptr_t>(_Unwind_GetIP(context));
            for (std::size_t i = 0; i < search.replaced->size(); ++i)
            {
                const Replaced& old = (*search.replaced)[i];
                if (at > old.address + JumpSize && at <= old.address + old.size) search.found = static_cast<int>(i);
            }
            return _URC_NO_REASON;
        }

        inline void searchStack(int)
        {
            const int saved = errno;
            _Unwind_Backtrace(searchFrame, nullptr);
            stackSearch().answered = true;
            errno = saved;
        }

        // The name of a function whose old code a thread is still in, or "". One thread at a time
        // looks through its own stack while the others run.
        // shortcut: unwinding in a signal handler can wait on the loader's lock, as a profiler's does.
        inline std::string stillRunning(const std::vector<Replaced>& replaced)
        {
            static std::vector<Replaced> looked; // a late handler may still read it
            looked = replaced;
            StackSearch& search = stackSearch();
            search.replaced = &looked;
            search.found = -1;
            const int signal = SIGRTMAX - 4;
            struct sigaction action = {};
            action.sa_handler = searchStack;
            action.sa_flags = SA_RESTART;
            libcSigaction(signal, &action);
            const pid_t self = static_cast<pid_t>(syscall(SYS_gettid));
            const timespec moment = {0, 100000};
            for (const Entry& task : list("/proc/self/task"))
            {
                const pid_t thread = static_cast<pid_t>(std::atoi(task.path.c_str() + task.path.rfind('/') + 1));
                if (thread == self) // a loop of the program's own may be what calls update()
                    _Unwind_Backtrace(searchFrame, nullptr);
                else
                {
                    search.answered = false;
                    if (syscall(SYS_tgkill, getpid(), thread, signal) != 0) continue;
                    for (int waited = 0; !search.answered && waited < 1000; ++waited) // it may block the signal
                        nanosleep(&moment, nullptr);
                }
                if (search.found >= 0) break;
            }
            if (search.found < 0) return "";
            const std::string& name = looked[static_cast<std::size_t>(search.found.load())].name;
            int status = 0;
            char* const readable = abi::__cxa_demangle(name.c_str(), nullptr, nullptr, &status);
            const std::string text = readable ? readable : name;
            std::free(readable);
            return text;
        }

        // Writes all jumps with every other thread held outside the bytes being replaced.
        inline bool commit(const std::vector<Write>& writes, Overwritten& undo)
        {
            undo.reserve(undo.size() + writes.size());
            for (const Write& write : writes)
                undo.emplace_back(write.address, std::string(reinterpret_cast<const char*>(write.address), JumpSize));
            const timespec moment = {0, 1000000};
            for (int attempt = 0; attempt < 100; ++attempt)
            {
                int threads = 0;
                if (pauseThreads(threads) < 0)
                {
                    resumeThreads();
                    return false; // it blocks the signal; trying again would only stall the program
                }
                bool safe = true;
                for (int i = 0; safe && i < threads; ++i)
                {
                    const std::uintptr_t at = pauseState().at[i];
                    for (const Write& write : writes)
                        if (at > write.address && at < write.address + JumpSize) safe = false;
                }
                bool written = true;
                if (safe)
                    for (const Write& write : writes)
                        written = writeCode(write.address, write.bytes, JumpSize) && written;
                resumeThreads();
                if (safe) return written;
                nanosleep(&moment, nullptr);
            }
            return false;
        }

        // Before unloading anything: no library may still jump into another.
        inline void restore(Overwritten& undo)
        {
            for (std::size_t i = undo.size(); i-- > 0;)
                writeCode(undo[i].first, undo[i].second.data(), undo[i].second.size());
            undo.clear();
        }

        // True when loading the library runs code of its own, such as global constructors.
        inline bool hasInitializers(const std::string& path)
        {
            const std::string file = readBinary(path);
            Elf64_Ehdr header;
            if (file.size() < sizeof header) return true;
            std::memcpy(&header, file.data(), sizeof header);
            for (std::size_t i = 0; i < header.e_shnum; ++i)
            {
                Elf64_Shdr section;
                if (header.e_shoff + (i + 1) * sizeof section > file.size()) return true;
                std::memcpy(&section, file.data() + header.e_shoff + i * sizeof section, sizeof section);
                // One entry belongs to the C runtime.
                if (section.sh_type == SHT_INIT_ARRAY) return section.sh_size > sizeof(void*);
            }
            return false;
        }

        // A patch must not run constructors: they would build the program's globals a second time.
        // What needs building anew restarts instead. False when the file cannot be changed.
        inline bool dropInitializers(const std::string& path)
        {
            const std::string file = readBinary(path);
            Elf64_Ehdr header;
            if (file.size() < sizeof header) return false;
            std::memcpy(&header, file.data(), sizeof header);
            for (std::size_t i = 0; i < header.e_phnum; ++i)
            {
                Elf64_Phdr segment;
                if (header.e_phoff + (i + 1) * sizeof segment > file.size()) return false;
                std::memcpy(&segment, file.data() + header.e_phoff + i * sizeof segment, sizeof segment);
                if (segment.p_type != PT_DYNAMIC) continue;
                if (segment.p_offset > file.size() || segment.p_filesz > file.size() - segment.p_offset) return false;
                for (std::size_t at = 0; at + sizeof(Elf64_Dyn) <= segment.p_filesz; at += sizeof(Elf64_Dyn))
                {
                    Elf64_Dyn entry;
                    std::memcpy(&entry, file.data() + segment.p_offset + at, sizeof entry);
                    if (entry.d_tag == DT_NULL) break;
                    if (entry.d_tag != DT_INIT_ARRAYSZ) continue;
                    entry.d_un.d_val = 0;
                    std::fstream out(path, std::ios::in | std::ios::out | std::ios::binary);
                    out.seekp(static_cast<std::streamoff>(segment.p_offset + at));
                    return static_cast<bool>(out.write(reinterpret_cast<const char*>(&entry), sizeof entry));
                }
                return true;
            }
            return false;
        }

        struct Module // the program or one of its libraries
        {
            std::string path;
            std::uintptr_t base;
        };

        inline int loaderCount(dl_phdr_info* info, std::size_t, void* count)
        {
            *static_cast<std::uint64_t*>(count) = info->dlpi_adds + info->dlpi_subs;
            return 1; // every entry has the same totals
        }

        // Of the file mapped at `base`, from /proc: the file on disk may have been replaced since.
        inline std::uint64_t mappedInode(std::uintptr_t address)
        {
            std::ifstream maps("/proc/self/maps");
            for (std::string line; std::getline(maps, line);)
            {
                std::istringstream fields(line);
                std::uintptr_t from = 0, to = 0;
                char dash = 0;
                std::string permissions, offset, device;
                std::uint64_t inode = 0;
                fields >> std::hex >> from >> dash >> to >> permissions >> offset >> device >> std::dec >> inode;
                if (inode && address >= from && address < to) return inode;
            }
            return 0;
        }

        inline int addModule(dl_phdr_info* info, std::size_t, void* list)
        {
            std::vector<Module>& modules = *static_cast<std::vector<Module>*>(list);
            const std::string name = info->dlpi_name ? info->dlpi_name : "";
            // The program itself has no name; /proc keeps the file it was started from.
            if (modules.empty())
                modules.push_back({"/proc/self/exe", info->dlpi_addr});
            else if (name.find('/') != std::string::npos) // not the kernel's vdso
                modules.push_back({name, info->dlpi_addr});
            return 0;
        }
#endif

        // No shell, so no quoting.
        inline bool invoke(std::vector<std::string> compiler, const std::string& response, const std::string& log)
        {
            compiler.push_back("@" + response);
            return execute(compiler, log);
        }

        // "key = value" lines; "#" starts a comment line. False with a message in `error`.
        inline bool readConfig(const std::string& path, Config& config, std::string& error)
        {
            std::ifstream file(path);
            if (!file)
            {
                error = "cannot read " + path;
                return false;
            }
            const auto trim = [](const std::string& text) {
                const std::size_t first = text.find_first_not_of(" \t\r"), last = text.find_last_not_of(" \t\r");
                return first == std::string::npos ? std::string() : text.substr(first, last - first + 1);
            };
            int number = 0;
            for (std::string line; std::getline(file, line);)
            {
                ++number;
                line = trim(line);
                if (line.empty() || line[0] == '#') continue;
                const std::size_t equals = line.find('=');
                const std::string key = trim(line.substr(0, equals));
                const std::string value = equals == std::string::npos ? "" : trim(line.substr(equals + 1));
                if (!value.empty() && key == "watch")
                    config.watch.push_back(normalize(value));
                else if (!value.empty() && key == "exclude")
                    config.excluded.push_back(value);
                else if (!value.empty() && key == "extension")
                    config.extensions.push_back(withDot(value));
                else if (!value.empty() && key == "objects")
                    config.objects.push_back(normalize(value));
                else if (!value.empty() && key == "build")
                    config.build = value;
                else if (!value.empty() && key == "run")
                    config.run = value;
                else
                {
                    error = path + " line " + std::to_string(number) +
                            ": expected watch, exclude, extension, objects, build or run = value";
                    return false;
                }
            }
            return true;
        }

        // Type name -> the layouts it has. A function cannot be swapped for one that expects
        // another layout than the data already in memory, so this is how hrcpp knows to restart.
        using Layouts = std::map<std::string, std::set<std::string>>;

        struct Unit // a compiled source file, as its debug information names it
        {
            std::string source, flags;
        };

        struct Die // one debug information entry
        {
            int depth;
            std::size_t offset, type;
            std::string tag, name, size, location, slot, bits, count;
            bool declaration;
            std::string value; // of an enumerator
        };

        inline bool isRecord(const Die& die)
        {
            return die.tag == "structure_type" || die.tag == "class_type" || die.tag == "union_type";
        }

        // One compilation unit's types, added to `layouts`.
        inline void addLayouts(std::vector<Die>& dies, Layouts& layouts)
        {
            std::map<std::size_t, std::size_t> at; // offset -> index
            for (std::size_t i = 0; i < dies.size(); ++i)
                at[dies[i].offset] = i;
            for (const Die& die : dies) // "typedef struct { } Name" is known by the typedef
                if (die.tag == "typedef" && at.count(die.type) && dies[at[die.type]].name.empty())
                    dies[at[die.type]].name = die.name;

            std::vector<std::string> names(dies.size()), scope;
            for (std::size_t i = 0; i < dies.size(); ++i)
            {
                const Die& die = dies[i];
                scope.resize(static_cast<std::size_t>(die.depth) + 1);
                std::string prefix;
                for (int depth = 0; depth < die.depth; ++depth)
                    prefix += scope[static_cast<std::size_t>(depth)];
                if (!die.name.empty()) names[i] = prefix + die.name;
                const bool nests = die.tag == "namespace" || die.tag == "subprogram" || isRecord(die);
                scope.back() = nests ? die.name + "::" : "";
            }

            for (std::size_t i = 0; i < dies.size(); ++i)
                if (dies[i].tag == "enumeration_type" && !dies[i].declaration && !names[i].empty())
                {
                    std::string text = "enum " + dies[i].size + ";";
                    for (std::size_t c = i + 1; c < dies.size() && dies[c].depth > dies[i].depth; ++c)
                        text += dies[c].name + "=" + dies[c].value + ";";
                    layouts[names[i]].insert(text);
                }
            std::function<std::string(std::size_t)> members;
            std::function<std::string(std::size_t, int)> type = [&](std::size_t offset, int limit) -> std::string {
                const auto found = at.find(offset);
                if (found == at.end() || limit > 16) return "void";
                const std::size_t i = found->second;
                const Die& die = dies[i];
                if (die.tag == "pointer_type") return type(die.type, limit + 1) + "*";
                if (die.tag == "reference_type" || die.tag == "rvalue_reference_type")
                    return type(die.type, limit + 1) + "&";
                if (die.tag == "array_type")
                {
                    std::string text = type(die.type, limit + 1);
                    for (std::size_t c = i + 1; c < dies.size() && dies[c].depth > die.depth; ++c)
                        text += "[" + dies[c].count + "]";
                    return text;
                }
                if (die.tag == "typedef" || die.tag == "const_type" || die.tag == "volatile_type")
                    return type(die.type, limit + 1);
                if (!names[i].empty()) return names[i];
                return isRecord(die) && limit < 8 ? "{" + members(i) + "}" : die.tag;
            };
            members = [&](std::size_t record) -> std::string {
                std::string text = dies[record].size + ";";
                for (std::size_t c = record + 1; c < dies.size() && dies[c].depth > dies[record].depth; ++c)
                {
                    const Die& member = dies[c];
                    if (member.depth != dies[record].depth + 1 || member.declaration) continue;
                    if (member.tag == "member" || member.tag == "inheritance")
                        text += member.name + "@" + member.location + member.bits + ":" + type(member.type, 1) + ";";
                }
                for (std::size_t c = record + 1; c < dies.size() && dies[c].depth > dies[record].depth; ++c)
                    if (dies[c].depth == dies[record].depth + 1 && !dies[c].slot.empty())
                        text += "virtual " + dies[c].name + "@" + dies[c].slot + ";";
                return text;
            };
            for (std::size_t i = 0; i < dies.size(); ++i)
                if (isRecord(dies[i]) && !dies[i].declaration && !names[i].empty())
                    layouts[names[i]].insert(members(i));
            dies.clear();
        }

        // What a running program does not take from a patch: main, which never starts over, and the
        // starting values of globals, which keep their current ones. A change to either shows as a
        // different number for that name.
        using Starts = std::map<std::string, std::size_t>;
        using Calls = std::map<std::string, std::set<std::string>>; // function, what it calls in other files

        inline bool isStartup(const std::string& function) // runs the constructors of a file's globals
        {
            return function.compare(0, 6, ".init:") == 0 || function.compare(0, 15, "_GLOBAL__sub_I_") == 0 ||
                   function.find("__static_initialization_and_destruction") != std::string::npos ||
                   function.compare(0, 21, "__cxx_global_var_init") == 0;
        }

        // A patch gets its own copy of what only its file can see: statics, anonymous namespaces and
        // hidden globals. "~key" marks a function that reaches such a variable, so it must not take
        // the running one's place; "%key" one that the program's symbol table will not show.
        inline void markPrivateUsers(const std::string& file, const std::vector<Elf64_Shdr>& sections,
                                     const char* sectionNames, const std::vector<Elf64_Sym>& symbols,
                                     const std::vector<std::size_t>& homes, const char* names, Starts& starts)
        {
            std::map<std::pair<std::size_t, std::uint64_t>, std::size_t> at; // section, offset -> symbol
            for (std::size_t i = 0; i < symbols.size(); ++i)
            {
                const int type = ELF64_ST_TYPE(symbols[i].st_info);
                if (homes[i] && (type == STT_FUNC || type == STT_OBJECT || type == STT_TLS))
                    at[{homes[i], symbols[i].st_value}] = i;
            }
            const auto compilers = [](const std::string& name) {
                return name.compare(0, 3, "DW.") == 0 || name.compare(0, 7, "__clang") == 0 ||
                       name.compare(0, 4, "_ZTW") == 0 || name.compare(0, 4, "_ZTH") == 0 || name == "_ZStL8__ioinit";
            };
            // What each section's symbols point at: private variables directly, or through private
            // code and constants such as a local class's vtable.
            std::vector<std::vector<std::size_t>> next(symbols.size());
            std::vector<char> uses(symbols.size(), 0);
            for (const Elf64_Shdr& fixes : sections)
            {
                if (fixes.sh_type != SHT_RELA || fixes.sh_info >= sections.size()) continue;
                const auto first = at.lower_bound({fixes.sh_info, 0});
                if (first == at.end() || first->first.first != fixes.sh_info) continue;
                for (std::size_t i = 0; i < fixes.sh_size / sizeof(Elf64_Rela); ++i)
                {
                    Elf64_Rela fix;
                    std::memcpy(&fix, file.data() + fixes.sh_offset + i * sizeof fix, sizeof fix);
                    auto from = at.upper_bound({fixes.sh_info, fix.r_offset});
                    if (from == at.begin() || ELF64_R_SYM(fix.r_info) >= symbols.size()) continue;
                    --from;
                    if (from->first.first != fixes.sh_info ||
                        fix.r_offset >= from->first.second + symbols[from->second].st_size)
                        continue;
                    std::size_t to = ELF64_R_SYM(fix.r_info);
                    const Elf64_Sym& used = symbols[to];
                    if (!homes[to]) continue; // another file's
                    const bool section = ELF64_ST_TYPE(used.st_info) == STT_SECTION;
                    if (!section && ELF64_ST_BIND(used.st_info) != STB_LOCAL &&
                        ELF64_ST_VISIBILITY(used.st_other) == STV_DEFAULT)
                        continue; // the program's own takes its place
                    if (compilers(names + used.st_name)) continue;
                    const Elf64_Shdr& in = sections[homes[to]];
                    const bool variable =
                        (in.sh_flags & SHF_WRITE) && std::strncmp(sectionNames + in.sh_name, ".data.rel.ro", 12) != 0;
                    if (variable)
                        uses[from->second] = 1;
                    else if (!section)
                        next[from->second].push_back(to);
                    else
                    {
                        const auto found = at.find({homes[to], static_cast<std::uint64_t>(fix.r_addend + 4)});
                        const auto other = at.find({homes[to], static_cast<std::uint64_t>(fix.r_addend)});
                        if (found != at.end()) next[from->second].push_back(found->second);
                        if (other != at.end()) next[from->second].push_back(other->second);
                    }
                }
            }
            for (bool more = true; more;) // and whoever reaches such a one
            {
                more = false;
                for (std::size_t i = 0; i < symbols.size(); ++i)
                    for (std::size_t to : next[i])
                        if (!uses[i] && uses[to]) uses[i] = 1, more = true;
            }
            std::string source;
            for (std::size_t i = 0; i < symbols.size(); ++i)
            {
                const Elf64_Sym& symbol = symbols[i];
                const std::string name = names + symbol.st_name;
                if (ELF64_ST_TYPE(symbol.st_info) == STT_FILE) source = name;
                if (ELF64_ST_TYPE(symbol.st_info) != STT_FUNC || !homes[i] || compilers(name)) continue;
                const bool local = ELF64_ST_BIND(symbol.st_info) == STB_LOCAL;
                const std::string key = local ? source + "\n" + name : name;
                if (uses[i]) starts["~" + key] = 0;
                if (!local && ELF64_ST_VISIBILITY(symbol.st_other) != STV_DEFAULT) starts["%" + key] = 0;
            }
        }

        inline Starts readStarts(const std::string& object, Calls* calls = nullptr)
        {
            Starts starts;
            const std::string file = readBinary(object);
            Elf64_Ehdr header;
            if (file.size() < sizeof header) return starts;
            std::memcpy(&header, file.data(), sizeof header);
            std::vector<Elf64_Shdr> sections;
            std::size_t nameTable = 0;
            if (!readSections(file, header, sections, nameTable)) return starts;
            const char* const sectionNames = file.data() + sections[nameTable].sh_offset;
            for (const Elf64_Shdr& table : sections)
            {
                if (table.sh_type != SHT_SYMTAB) continue;
                const char* const names = file.data() + sections[table.sh_link].sh_offset;
                std::vector<Elf64_Sym> symbols(table.sh_size / sizeof(Elf64_Sym));
                std::memcpy(symbols.data(), file.data() + table.sh_offset, symbols.size() * sizeof(Elf64_Sym));

                // The section each symbol is in, 0 for none. Past 65279 it stands in a table of its own.
                std::vector<std::size_t> homes(symbols.size());
                for (std::size_t i = 0; i < symbols.size(); ++i)
                    homes[i] = symbols[i].st_shndx < SHN_LORESERVE ? symbols[i].st_shndx : 0;
                for (const Elf64_Shdr& more : sections)
                    if (more.sh_type == SHT_SYMTAB_SHNDX && &sections[more.sh_link] == &table)
                        for (std::size_t i = 0; i < std::min<std::size_t>(symbols.size(), more.sh_size / 4); ++i)
                            if (symbols[i].st_shndx == SHN_XINDEX)
                            {
                                std::uint32_t home = 0;
                                std::memcpy(&home, file.data() + more.sh_offset + i * sizeof home, sizeof home);
                                homes[i] = home < sections.size() ? home : 0;
                            }
                const auto homeOf = [&](const Elf64_Sym& symbol) { return homes[&symbol - symbols.data()]; };

                // What a relocation points at, by content where the place in the file may move.
                const auto target = [&](const Elf64_Rela& fix) -> std::string {
                    if (ELF64_R_SYM(fix.r_info) >= symbols.size()) return "";
                    const Elf64_Sym& symbol = symbols[ELF64_R_SYM(fix.r_info)];
                    if (!homeOf(symbol)) return names + symbol.st_name;
                    const Elf64_Shdr& in = sections[homeOf(symbol)];
                    std::string section = sectionNames + in.sh_name;
                    if (section.compare(0, 7, ".rodata") != 0)
                    {
                        if (ELF64_ST_TYPE(symbol.st_info) != STT_SECTION) return names + symbol.st_name;
                        if (!(in.sh_flags & SHF_WRITE)) return section;
                        const std::int64_t wanted = fix.r_addend + 4;
                        for (const Elf64_Sym& named : symbols)
                            if (homeOf(named) == homeOf(symbol) && ELF64_ST_TYPE(named.st_info) == STT_OBJECT &&
                                wanted >= static_cast<std::int64_t>(named.st_value) &&
                                wanted < static_cast<std::int64_t>(named.st_value + named.st_size))
                                return section + ":" + (names + named.st_name);
                        return section + "+" + std::to_string(wanted);
                    }
                    const int type = ELF64_R_TYPE(fix.r_info);
                    const bool relative = type == R_X86_64_PC32 || type == R_X86_64_PLT32;
                    const std::size_t at =
                        static_cast<std::size_t>(symbol.st_value + fix.r_addend + (relative ? 4 : 0));
                    if (at >= in.sh_size) return section;
                    const char* const data = file.data() + in.sh_offset + at;
                    if (in.sh_entsize && !(in.sh_flags & SHF_STRINGS))
                        return std::string(data, std::min<std::size_t>(in.sh_entsize, in.sh_size - at));
                    // A named constant, such as a table: all of it, and which part is meant.
                    for (const Elf64_Sym& named : symbols)
                        if (homeOf(named) == homeOf(symbol) && ELF64_ST_TYPE(named.st_info) == STT_OBJECT &&
                            at >= named.st_value && at - named.st_value < named.st_size &&
                            named.st_size <= in.sh_size - named.st_value)
                            return std::to_string(at - named.st_value) + ":" +
                                   std::string(file.data() + in.sh_offset + named.st_value, named.st_size);
                    // Unnamed: a string, or a number, which may well start with zero bytes.
                    const std::size_t text = strnlen(data, in.sh_size - at);
                    return std::string(data, std::max(text, std::min<std::size_t>(8, in.sh_size - at)));
                };

                std::vector<std::vector<const Elf64_Shdr*>> fixesOf(sections.size());
                for (const Elf64_Shdr& fixes : sections)
                    if (fixes.sh_type == SHT_RELA && fixes.sh_info < sections.size())
                        fixesOf[fixes.sh_info].push_back(&fixes);
                const auto defined = [&](const Elf64_Sym& symbol) {
                    return homeOf(symbol) && symbol.st_value <= sections[homeOf(symbol)].sh_size &&
                           symbol.st_size <= sections[homeOf(symbol)].sh_size - symbol.st_value;
                };
                std::map<std::pair<std::size_t, std::size_t>, std::size_t> functionAt; // section, offset
                for (std::size_t i = 0; i < symbols.size(); ++i)
                    if (ELF64_ST_TYPE(symbols[i].st_info) == STT_FUNC && defined(symbols[i]))
                        functionAt[{homes[i], symbols[i].st_value}] = i;

                // One variable or function; `calls` gets the symbols a function calls.
                const auto read = [&](const Elf64_Sym& symbol, std::vector<std::size_t>* calls) {
                    const Elf64_Shdr& in = sections[homeOf(symbol)];
                    std::string content = std::to_string(symbol.st_size) + ":";
                    if (in.sh_type != SHT_NOBITS)
                        content.append(file, in.sh_offset + symbol.st_value, symbol.st_size);
                    else
                        content.append(symbol.st_size, '\0'); // from zero to a value moves it out of .bss
                    for (const Elf64_Shdr* fixes : fixesOf[homeOf(symbol)])
                        for (std::size_t i = 0; i < fixes->sh_size / sizeof(Elf64_Rela); ++i)
                        {
                            Elf64_Rela fix;
                            std::memcpy(&fix, file.data() + fixes->sh_offset + i * sizeof fix, sizeof fix);
                            if (fix.r_offset < symbol.st_value || fix.r_offset >= symbol.st_value + symbol.st_size)
                                continue;
                            content += std::to_string(fix.r_offset - symbol.st_value) + "=" + target(fix) + ";";

                            const int type = ELF64_R_TYPE(fix.r_info);
                            if (!calls || in.sh_type == SHT_NOBITS || fix.r_offset == 0 ||
                                (type != R_X86_64_PLT32 && type != R_X86_64_PC32) ||
                                ELF64_R_SYM(fix.r_info) >= symbols.size())
                                continue;
                            const unsigned char before = file[in.sh_offset + fix.r_offset - 1];
                            if (before != 0xE8 && before != 0xE9) continue; // only its address is taken
                            std::size_t called = ELF64_R_SYM(fix.r_info);
                            if (ELF64_ST_TYPE(symbols[called].st_info) == STT_SECTION)
                            {
                                const auto at =
                                    functionAt.find({homes[called], static_cast<std::size_t>(fix.r_addend + 4)});
                                if (at == functionAt.end()) continue;
                                called = at->second;
                            }
                            calls->push_back(called);
                        }
                    return content;
                };

                // A function together with what it calls in this file, such as a global's constructor.
                // What it calls in other files is noted in `outside`, and followed by constructed().
                std::map<std::size_t, std::pair<std::string, std::vector<std::size_t>>> functions;
                const auto closure = [&](std::size_t first, std::set<std::string>* outside) {
                    std::map<std::string, std::string> reached; // by name, so order in the file is no change
                    std::set<std::size_t> seen = {first};
                    std::vector<std::size_t> next = {first};
                    while (!next.empty())
                    {
                        const std::size_t at = next.back();
                        next.pop_back();
                        auto found = functions.find(at);
                        if (found == functions.end())
                        {
                            found =
                                functions.emplace(at, std::make_pair(std::string(), std::vector<std::size_t>())).first;
                            found->second.first = read(symbols[at], &found->second.second);
                        }
                        reached[names + symbols[at].st_name] = found->second.first;
                        for (std::size_t called : found->second.second)
                        {
                            if (!defined(symbols[called]))
                            {
                                if (outside) outside->insert(names + symbols[called].st_name);
                            }
                            else if (ELF64_ST_TYPE(symbols[called].st_info) == STT_FUNC && seen.insert(called).second)
                                next.push_back(called);
                        }
                    }
                    std::string content;
                    for (const auto& function : reached)
                        content += function.second;
                    return std::hash<std::string>()(content);
                };

                // Code that reaches another file's symbol directly, as -fPIE code does, cannot be linked
                // into a shared library. "!" marks such an object.
                for (const Elf64_Shdr& fixes : sections)
                {
                    if (fixes.sh_type != SHT_RELA || fixes.sh_info >= sections.size() ||
                        !(sections[fixes.sh_info].sh_flags & SHF_EXECINSTR))
                        continue;
                    for (std::size_t i = 0; i < fixes.sh_size / sizeof(Elf64_Rela); ++i)
                    {
                        Elf64_Rela fix;
                        std::memcpy(&fix, file.data() + fixes.sh_offset + i * sizeof fix, sizeof fix);
                        if (ELF64_R_TYPE(fix.r_info) != R_X86_64_PC32 || ELF64_R_SYM(fix.r_info) >= symbols.size())
                            continue;
                        const Elf64_Sym& used = symbols[ELF64_R_SYM(fix.r_info)];
                        if (used.st_shndx == SHN_UNDEF && ELF64_ST_VISIBILITY(used.st_other) == STV_DEFAULT)
                            starts["!"] = 0;
                    }
                }

                markPrivateUsers(file, sections, sectionNames, symbols, homes, names, starts);

                // What the loader runs itself, such as an __attribute__((constructor)) function.
                for (const Elf64_Shdr& fixes : sections)
                {
                    if (fixes.sh_type != SHT_RELA || fixes.sh_info >= sections.size() ||
                        std::strncmp(sectionNames + sections[fixes.sh_info].sh_name, ".init_array", 11) != 0)
                        continue;
                    for (std::size_t i = 0; i < fixes.sh_size / sizeof(Elf64_Rela); ++i)
                    {
                        Elf64_Rela fix;
                        std::memcpy(&fix, file.data() + fixes.sh_offset + i * sizeof fix, sizeof fix);
                        std::size_t run = ELF64_R_SYM(fix.r_info);
                        if (run >= symbols.size()) continue;
                        if (ELF64_ST_TYPE(symbols[run].st_info) == STT_SECTION)
                        {
                            const auto at = functionAt.find({homes[run], static_cast<std::size_t>(fix.r_addend)});
                            if (at == functionAt.end()) continue;
                            run = at->second;
                        }
                        if (!defined(symbols[run])) continue;
                        std::set<std::string> outside;
                        starts[".init:" + std::string(names + symbols[run].st_name)] = closure(run, &outside);
                        for (const std::string& other : outside)
                            starts["?" + other] = 0;
                    }
                }

                for (std::size_t i = 0; i < symbols.size(); ++i)
                {
                    const Elf64_Sym& symbol = symbols[i];
                    if (!defined(symbol)) continue;
                    const std::string name = names + symbol.st_name;
                    const int type = ELF64_ST_TYPE(symbol.st_info);
                    const bool shared = ELF64_ST_BIND(symbol.st_info) != STB_LOCAL;
                    if (type == STT_FUNC)
                    {
                        starts["=" + name] = std::hash<std::string>()(read(symbol, nullptr));
                        std::set<std::string> outside;
                        if (isStartup(name))
                            starts[name] = closure(i, &outside);
                        else if (name == "main")
                            starts[name] = std::hash<std::string>()(read(symbol, nullptr));
                        else if (shared) // counts only if another file's global is built by it
                            starts["@" + name] = closure(i, calls ? &(*calls)[name] : nullptr);
                        for (const std::string& other : outside)
                            starts["?" + other] = 0;
                    }
                    // Vtables, type information and guards are the compiler's own.
                    else if (type == STT_OBJECT && shared && name.compare(0, 3, "_ZT") != 0 &&
                             name.compare(0, 4, "_ZGV") != 0 && name.compare(0, 3, "DW.") != 0)
                        starts[name] = std::hash<std::string>()(read(symbol, nullptr));
                }
            }
            return starts;
        }

        // Every function that runs while globals are built, in whichever file: what the startup code
        // calls ("?name"), and what those call in turn. Only the objects on that way are read again,
        // and what is learnt stays in `known`. An old answer stays good: a function on the way that
        // comes to call something else has changed, and that restarts the program.
        // shortcut: not what is reached through a virtual call or a function pointer.
        inline std::set<std::string> constructed(const std::map<std::string, Starts>& objects, Calls& known)
        {
            std::set<std::string> reached;
            std::vector<std::string> next;
            const auto reach = [&](const std::string& name) {
                if (reached.insert(name).second) next.push_back(name);
            };
            for (const auto& object : objects)
                for (auto start = object.second.lower_bound("?");
                     start != object.second.end() && start->first[0] == '?'; ++start)
                    reach(start->first.substr(1));
            std::map<std::string, Calls> read; // by object
            while (!next.empty())
            {
                const std::string name = next.back();
                next.pop_back();
                auto found = known.find(name);
                if (found == known.end())
                {
                    Calls::mapped_type calls;
                    std::set<std::size_t> seen; // one object for each way it is defined
                    bool complete = true;
                    for (const auto& object : objects)
                    {
                        const auto defined = object.second.find("@" + name);
                        if (defined == object.second.end() || !seen.insert(defined->second).second) continue;
                        auto once = read.find(object.first);
                        if (once == read.end())
                        {
                            Calls of;
                            if (readStarts(object.first, &of).empty())
                            {
                                complete = false; // being rewritten: ask again next time
                                continue;
                            }
                            once = read.emplace(object.first, std::move(of)).first;
                        }
                        const Calls::mapped_type& more = once->second[name];
                        calls.insert(more.begin(), more.end());
                    }
                    if (!complete || seen.empty()) // not all known, or not from these objects
                    {
                        for (const std::string& call : calls)
                            reach(call);
                        continue;
                    }
                    found = known.emplace(name, std::move(calls)).first;
                }
                for (const std::string& call : found->second)
                    reach(call);
            }
            return reached;
        }

        // The first name that would not be taken over, or "".
        inline std::string changedStart(const Starts& before, const Starts& after,
                                        const std::set<std::string>& constructs)
        {
            for (const auto& now : after)
            {
                if (now.first[0] == '=' || (now.first[0] == '@' && !constructs.count(now.first.substr(1)))) continue;
                const auto old = before.find(now.first);
                if (old != before.end() && old->second != now.second) return now.first;
            }
            return "";
        }

        // The debug sections of a program or object file. An object file's are relocated, as the
        // linker would have done, into copies.
        struct Dwarf
        {
            std::string info, abbrev, strings, lineStrings, stringOffsets;
        };

        // False when the file has no debug information. `broken` is set when it has some that
        // cannot be read here, such as a compressed one (-gz).
        inline bool readDwarf(const std::string& path, Dwarf& dwarf, bool& broken)
        {
            std::ifstream file(path, std::ios::binary);
            Elf64_Ehdr header;
            if (!file.read(reinterpret_cast<char*>(&header), sizeof header) ||
                std::memcmp(header.e_ident, ELFMAG, SELFMAG) != 0 || header.e_ident[EI_CLASS] != ELFCLASS64)
                return false;
            file.seekg(0, std::ios::end);
            const std::size_t size = static_cast<std::size_t>(file.tellg());
            const auto load = [&](void* into, std::size_t offset, std::size_t length) {
                if (offset > size || length > size - offset) return false;
                file.seekg(static_cast<std::streamoff>(offset));
                return static_cast<bool>(file.read(static_cast<char*>(into), static_cast<std::streamsize>(length)));
            };
            const auto contents = [&](const Elf64_Shdr& section, std::string& into) {
                if (section.sh_offset > size || section.sh_size > size - section.sh_offset) return false;
                into.resize(section.sh_size);
                return into.empty() || load(&into[0], section.sh_offset, into.size());
            };
            std::string names;
            Elf64_Shdr first;
            if (!load(&first, header.e_shoff, sizeof first)) return false;
            if (sectionCount(header, first) > size / sizeof first) return false;
            std::vector<Elf64_Shdr> sections(sectionCount(header, first));
            const std::size_t nameTable = sectionNameTable(header, first);
            if (nameTable >= sections.size() ||
                !load(sections.data(), header.e_shoff, sections.size() * sizeof first) ||
                !contents(sections[nameTable], names))
                return false;

            std::map<std::size_t, std::string*> wanted; // by section number
            for (std::size_t i = 0; i < sections.size(); ++i)
            {
                const std::string name = sections[i].sh_name < names.size() ? names.c_str() + sections[i].sh_name : "";
                std::string* const into = name == ".debug_info"          ? &dwarf.info
                                          : name == ".debug_abbrev"      ? &dwarf.abbrev
                                          : name == ".debug_str"         ? &dwarf.strings
                                          : name == ".debug_line_str"    ? &dwarf.lineStrings
                                          : name == ".debug_str_offsets" ? &dwarf.stringOffsets
                                                                         : nullptr;
                // Compressed the older way, or with types in sections that are not read.
                if (name == ".zdebug_info" || name == ".debug_types") broken = true;
                if (!into) continue;
                // shortcut: one section of each name, as without -fdebug-types-section.
                if ((sections[i].sh_flags & SHF_COMPRESSED) || !into->empty() || !contents(sections[i], *into))
                {
                    broken = true;
                    return false;
                }
                wanted[i] = into;
            }
            if (header.e_type == ET_REL)
                for (const Elf64_Shdr& fixes : sections)
                {
                    const auto target = wanted.find(fixes.sh_info);
                    if (fixes.sh_type != SHT_RELA || target == wanted.end() || fixes.sh_link >= sections.size())
                        continue;
                    std::string table, entries;
                    if (!contents(sections[fixes.sh_link], table) || !contents(fixes, entries))
                    {
                        broken = true;
                        return false;
                    }
                    std::string& into = *target->second;
                    for (std::size_t i = 0; i + sizeof(Elf64_Rela) <= entries.size(); i += sizeof(Elf64_Rela))
                    {
                        Elf64_Rela fix;
                        std::memcpy(&fix, entries.data() + i, sizeof fix);
                        const std::size_t at = ELF64_R_SYM(fix.r_info) * sizeof(Elf64_Sym);
                        const std::size_t width = ELF64_R_TYPE(fix.r_info) == R_X86_64_64   ? 8
                                                  : ELF64_R_TYPE(fix.r_info) == R_X86_64_32 ? 4
                                                                                            : 0;
                        if (!width || at + sizeof(Elf64_Sym) > table.size() || fix.r_offset > into.size() ||
                            width > into.size() - fix.r_offset)
                            continue;
                        Elf64_Sym symbol;
                        std::memcpy(&symbol, table.data() + at, sizeof symbol);
                        const std::uint64_t value = symbol.st_value + static_cast<std::uint64_t>(fix.r_addend);
                        std::memcpy(&into[fix.r_offset], &value, width); // little-endian
                    }
                }
            return !dwarf.info.empty();
        }

        // Reads forward through one section; `bad` after anything past the end.
        struct DwarfCursor
        {
            const std::string& data;
            std::size_t at, end;
            bool bad;

            std::uint64_t fixed(std::size_t width)
            {
                std::uint64_t value = 0;
                if (bad || width > 8 || width > end - at)
                {
                    bad = true;
                    return 0;
                }
                std::memcpy(&value, data.data() + at, width); // little-endian
                at += width;
                return value;
            }
            std::uint64_t leb(bool isSigned = false)
            {
                std::uint64_t value = 0;
                unsigned shift = 0, byte = 0x80;
                while ((byte & 0x80) && !bad)
                {
                    byte = static_cast<unsigned>(fixed(1));
                    if (shift < 64) value |= static_cast<std::uint64_t>(byte & 0x7f) << shift;
                    shift += 7;
                }
                if (isSigned && shift < 64 && (byte & 0x40)) value |= ~std::uint64_t(0) << shift;
                return value;
            }
            std::string skip(std::uint64_t length)
            {
                if (bad || length > end - at)
                {
                    bad = true;
                    return "";
                }
                at += length;
                return data.substr(at - length, length);
            }
        };

        inline std::string dwarfString(const std::string& section, std::uint64_t offset)
        {
            return offset < section.size() ? std::string(section.c_str() + offset) : std::string();
        }

        inline const char* dwarfTag(std::uint64_t tag)
        {
            switch (tag)
            {
            case 0x01:
                return "array_type";
            case 0x02:
                return "class_type";
            case 0x04:
                return "enumeration_type";
            case 0x0d:
                return "member";
            case 0x0f:
                return "pointer_type";
            case 0x10:
                return "reference_type";
            case 0x13:
                return "structure_type";
            case 0x15:
                return "subroutine_type";
            case 0x16:
                return "typedef";
            case 0x17:
                return "union_type";
            case 0x1c:
                return "inheritance";
            case 0x1f:
                return "ptr_to_member_type";
            case 0x26:
                return "const_type";
            case 0x2e:
                return "subprogram";
            case 0x35:
                return "volatile_type";
            case 0x39:
                return "namespace";
            case 0x42:
                return "rvalue_reference_type";
            default:
                return "other";
            }
        }

        struct Abbreviation
        {
            std::uint64_t tag;
            bool children;
            std::vector<std::array<std::uint64_t, 3>> attributes; // name, form, implicit value
        };

        struct DwarfUnit // where one compilation unit lies
        {
            std::size_t begin, body, end, abbreviations;
            unsigned version, address;
        };

        // One unit's types, added to `layouts`, and its source file. False if it cannot be read.
        inline bool readUnit(const Dwarf& dwarf, const DwarfUnit& unit, Layouts& layouts, Unit& source)
        {
            std::map<std::uint64_t, Abbreviation> table;
            DwarfCursor abbrev{dwarf.abbrev, std::min(unit.abbreviations, dwarf.abbrev.size()), dwarf.abbrev.size(),
                               false};
            for (std::uint64_t code; (code = abbrev.leb()) != 0 && !abbrev.bad;)
            {
                Abbreviation& one = table[code];
                one.tag = abbrev.leb();
                one.children = abbrev.fixed(1) != 0;
                while (!abbrev.bad)
                {
                    const std::uint64_t name = abbrev.leb(), form = abbrev.leb();
                    const std::uint64_t value = form == 0x21 ? abbrev.leb(true) : 0; // implicit_const
                    if (!name && !form) break;
                    one.attributes.push_back({{name, form, value}});
                }
            }

            std::vector<Die> dies;
            DwarfCursor cursor{dwarf.info, unit.body, unit.end, false};
            std::uint64_t stringsBase = 8; // past the header, when the unit does not say
            int depth = 0;
            while (cursor.at < cursor.end && !cursor.bad)
            {
                const std::size_t offset = cursor.at;
                const std::uint64_t code = cursor.leb();
                if (!code) // the end of a list of children
                {
                    if (--depth <= 0) break;
                    continue;
                }
                const auto found = table.find(code);
                if (found == table.end() || depth > 1000) return false;
                const bool root = depth == 0;
                Die die = {depth, offset, 0, dwarfTag(found->second.tag), "", "", "", "", "", "", false, ""};
                // Strings by index wait until the whole entry, and so their table's place, is read.
                std::vector<std::pair<std::uint64_t, std::uint64_t>> indexed;
                const auto text = [&](std::uint64_t name, const std::string& value) {
                    if (name == 0x03) die.name = value;
                    if (root && name == 0x03) source.source = value;
                    if (root && name == 0x1b) source.flags.insert(0, value + "\n"); // the directory, for now
                    if (root && name == 0x25) source.flags += value;
                };
                for (const auto& attribute : found->second.attributes)
                {
                    const std::uint64_t name = attribute[0];
                    std::uint64_t form = attribute[1], value = 0;
                    if (form == 0x16) form = cursor.leb(); // indirect
                    std::string bytes;
                    switch (form)
                    {
                    case 0x01:
                        value = cursor.fixed(unit.address);
                        break;
                    case 0x0b:
                    case 0x11:
                    case 0x0c:
                    case 0x25:
                    case 0x29:
                        value = cursor.fixed(1);
                        break;
                    case 0x05:
                    case 0x12:
                    case 0x26:
                    case 0x2a:
                        value = cursor.fixed(2);
                        break;
                    case 0x27:
                    case 0x2b:
                        value = cursor.fixed(3);
                        break;
                    case 0x06:
                    case 0x13:
                    case 0x17:
                    case 0x28:
                    case 0x2c:
                    case 0x1c:
                        value = cursor.fixed(4);
                        break;
                    case 0x07:
                    case 0x14:
                    case 0x20:
                    case 0x24:
                        value = cursor.fixed(8);
                        break;
                    case 0x1e:
                        bytes = cursor.skip(16);
                        break;
                    case 0x0d:
                        value = cursor.leb(true);
                        break;
                    case 0x0f:
                    case 0x15:
                    case 0x1a:
                    case 0x1b:
                    case 0x22:
                    case 0x23:
                        value = cursor.leb();
                        break;
                    case 0x10:
                        value = cursor.fixed(unit.version == 2 ? unit.address : 4);
                        break; // ref_addr
                    case 0x08: // string
                        bytes = dwarfString(dwarf.info, cursor.at);
                        cursor.skip(bytes.size() + 1);
                        break;
                    case 0x0e:
                        bytes = dwarfString(dwarf.strings, cursor.fixed(4));
                        break;
                    case 0x1f:
                        bytes = dwarfString(dwarf.lineStrings, cursor.fixed(4));
                        break;
                    case 0x0a:
                        bytes = cursor.skip(cursor.fixed(1));
                        break;
                    case 0x03:
                        bytes = cursor.skip(cursor.fixed(2));
                        break;
                    case 0x04:
                        bytes = cursor.skip(cursor.fixed(4));
                        break;
                    case 0x09:
                    case 0x18:
                        bytes = cursor.skip(cursor.leb());
                        break;
                    case 0x19:
                        value = 1;
                        break; // flag_present
                    case 0x21:
                        value = attribute[2];
                        break;
                    default:
                        return false;
                    }
                    const bool strx = form == 0x1a || (form >= 0x25 && form <= 0x28);
                    if (strx) indexed.emplace_back(name, value);
                    if (strx || name == 0x72)
                    {
                        if (name == 0x72) stringsBase = value;
                        continue;
                    }
                    const bool isText = form == 0x08 || form == 0x0e || form == 0x1f;
                    if (isText)
                    {
                        text(name, bytes);
                        continue;
                    }
                    const std::string shown = bytes.empty() ? std::to_string(value) : bytes;
                    if (name == 0x0b) die.size = shown;
                    if (name == 0x38) die.location = shown;
                    if (name == 0x1c) die.value = shown;
                    if (name == 0x4d) die.slot = shown;
                    if (name == 0x0c || name == 0x0d || name == 0x6b) die.bits += "," + shown;
                    if (name == 0x2f || name == 0x37) die.count = shown;
                    if (name == 0x3c) die.declaration = value != 0;
                    if (name == 0x49 && form >= 0x10 && form <= 0x15) // a reference
                        die.type = static_cast<std::size_t>(form == 0x10 ? value : unit.begin + value);
                }
                for (const auto& string : indexed)
                {
                    std::uint64_t at = 0;
                    const std::uint64_t slot = stringsBase + string.second * 4;
                    if (slot + 4 <= dwarf.stringOffsets.size()) std::memcpy(&at, dwarf.stringOffsets.data() + slot, 4);
                    text(string.first, dwarfString(dwarf.strings, at));
                }
                dies.push_back(std::move(die));
                if (found->second.children) ++depth;
                if (depth == 0) break;
            }
            if (cursor.bad) return false;
            if (source.flags.find(" -g1") != std::string::npos) return false; // no types to compare
            addLayouts(dies, layouts);
            const std::size_t line = source.flags.find('\n');
            if (line != std::string::npos)
            {
                if (!source.source.empty() && source.source[0] != '/')
                    source.source = source.flags.substr(0, line) + "/" + source.source;
                source.flags.erase(0, line + 1);
            }
            return true;
        }

        // The types of a program or object file, from its debug information. False when there is
        // none; `broken` when part of it could not be read, and then it cannot be trusted.
        inline bool readLayouts(const std::string& binary, Layouts& layouts, std::vector<Unit>* units = nullptr,
                                bool* broken = nullptr, unsigned jobs = 1)
        {
            Dwarf dwarf;
            bool bad = false;
            if (!readDwarf(binary, dwarf, bad))
            {
                if (bad && broken) *broken = true;
                return false;
            }
            std::vector<DwarfUnit> found;
            DwarfCursor cursor{dwarf.info, 0, dwarf.info.size(), false};
            while (cursor.at < cursor.end && !cursor.bad)
            {
                DwarfUnit unit = {cursor.at, 0, 0, 0, 0, 0};
                const std::uint64_t length = cursor.fixed(4);
                if (length >= 0xfffffff0 || length > cursor.end - cursor.at) // 64-bit DWARF, or cut short
                {
                    cursor.bad = true;
                    break;
                }
                unit.end = cursor.at + length;
                unit.version = static_cast<unsigned>(cursor.fixed(2));
                std::uint64_t kind = 1;
                if (unit.version >= 5)
                {
                    kind = cursor.fixed(1);
                    unit.address = static_cast<unsigned>(cursor.fixed(1));
                    unit.abbreviations = cursor.fixed(4);
                }
                else
                {
                    unit.abbreviations = cursor.fixed(4);
                    unit.address = static_cast<unsigned>(cursor.fixed(1));
                }
                if (unit.version < 2 || unit.version > 5 || unit.address > 8) cursor.bad = true;
                unit.body = cursor.at;
                if (kind == 1 || kind == 3) found.push_back(unit); // whole or partial units
                cursor.at = unit.end;
            }

            std::vector<Unit> sources(found.size());
            std::atomic<std::size_t> next(0);
            std::atomic<bool> failed(cursor.bad);
            std::mutex merging;
            const auto work = [&]() {
                Layouts own;
                for (std::size_t i; (i = next++) < found.size();)
                    if (!readUnit(dwarf, found[i], own, sources[i])) failed = true;
                const std::lock_guard<std::mutex> lock(merging);
                for (const auto& type : own)
                    layouts[type.first].insert(type.second.begin(), type.second.end());
            };
            std::vector<std::thread> threads;
            for (std::size_t i = 1; i < std::min<std::size_t>(jobs, found.size()); ++i)
                threads.emplace_back(work);
            work();
            for (std::thread& thread : threads)
                thread.join();
            if (failed && broken) *broken = true;
            if (units)
                for (const Unit& source : sources)
                    if (!source.source.empty()) units->push_back(source);
            return !found.empty() && !failed;
        }

        struct TypesRead // of one object file
        {
            bool ok;
            Layouts layouts;
            std::vector<Unit> units;
        };

        // Several object files at once: a changed header can rebuild thousands.
        inline std::vector<TypesRead> readAllLayouts(const std::vector<std::string>& objects, unsigned jobs)
        {
            std::vector<TypesRead> results(objects.size());
            std::atomic<std::size_t> next(0);
            const auto work = [&]() {
                for (std::size_t i; (i = next++) < objects.size();)
                    results[i].ok = readLayouts(objects[i], results[i].layouts, &results[i].units);
            };
            std::vector<std::thread> threads;
            for (std::size_t i = 1; i < std::min<std::size_t>(jobs, objects.size()); ++i)
                threads.emplace_back(work);
            work();
            for (std::thread& thread : threads)
                thread.join();
            return results;
        }

        // The first type that no longer looks as it did, or "".
        inline std::string changedLayout(const Layouts& before, const Layouts& after)
        {
            for (const auto& type : after)
            {
                const auto old = before.find(type.first);
                if (old == before.end()) continue;
                for (const std::string& layout : type.second)
                    if (!old->second.count(layout)) return type.first;
            }
            return "";
        }

        struct ProgramTypes // what the running program was built from
        {
            std::map<int, Layouts> layouts; // of each binary
            std::map<int, Layouts> patched; // added by patches; never touched by the reading thread
            std::map<int, std::vector<Unit>> units;
            bool broken;                                  // part of it could not be read
            std::map<int, std::set<std::string>> sources; // of each binary, from its debug information
            std::map<std::string, Starts> starts;         // of each object file, as it is running
            detail::Calls calls;                          // on the way from global constructors
        };

        // Of the rebuilt objects, those that belong in this program. A build may also rebuild tests
        // and tools. A source the program did not have is a new file if `linked`, the names of the
        // sources of the rebuilt program, holds it.
        inline std::vector<std::string> ownObjects(const std::vector<std::pair<std::string, Unit>>& objects,
                                                   const std::vector<Unit>& program,
                                                   const std::set<std::string>& linked)
        {
            std::map<std::string, std::string> known; // source -> flags it was built with
            for (const Unit& unit : program)
                known[unit.source] += "\n" + unit.flags + "\n";
            std::map<std::string, std::pair<std::string, bool>> chosen; // source -> object, same flags
            for (const auto& object : objects)
            {
                const std::string& source = object.second.source;
                const auto unit = known.find(source);
                if (unit == known.end() && !linked.count(source.substr(source.rfind('/') + 1))) continue;
                const bool sameFlags =
                    unit != known.end() && unit->second.find("\n" + object.second.flags + "\n") != std::string::npos;
                const auto old = chosen.find(source);
                if (old == chosen.end() || (sameFlags && !old->second.second))
                    chosen[source] = {object.first, sameFlags};
            }
            std::vector<std::string> paths;
            for (const auto& one : chosen)
                paths.push_back(one.second.first);
            return paths;
        }

        // How long to wait before looking at the files again. Ten times as long as looking took, so
        // that a big tree does not keep a core busy, but never more than two seconds.
        inline std::chrono::steady_clock::duration scanDelay(std::chrono::steady_clock::duration took,
                                                             std::chrono::milliseconds least)
        {
            const std::chrono::steady_clock::duration wanted = took * 10, most = std::chrono::seconds(2);
            return std::max<std::chrono::steady_clock::duration>(least, std::min(wanted, most));
        }

        // Modules are built with the host's C++ standard, so shared types keep one layout.
        inline const char* standardFlag()
        {
            return __cplusplus > 202302L   ? "-std=c++2c"
                   : __cplusplus > 202002L ? "-std=c++2b" // c++23, also known to older compilers
                   : __cplusplus > 201703L ? "-std=c++20"
                   : __cplusplus > 201402L ? "-std=c++17"
                   : __cplusplus > 201103L ? "-std=c++14"
                                           : "-std=c++11";
        }
    } // namespace detail

    HotReloader::HotReloader() : m_Compiler(HRCPP_COMPILER), m_BuildDirectory(detail::makeBuildDirectory())
    {
        char directory[4096];
        if (getcwd(directory, sizeof directory)) m_StartDirectory = directory;
    }

    HotReloader::~HotReloader()
    {
        if (m_Scan.valid()) m_Scan.wait();
        if (m_Pending.valid()) m_Pending.wait();
        // A patched program keeps running its patches: only the temporary files go.
        if (m_ObjectDirectories.empty()) unload();
        detail::removeTree(m_BuildDirectory);
    }

    bool HotReloader::setPatching(bool enabled)
    {
#ifdef __x86_64__
        m_Patching = enabled;
        return true;
#else
        return !enabled;
#endif
    }

    // ---- Settings -----------------------------------------------------------------------------

    void HotReloader::addSourceDirectory(const std::string& directory, bool recursive)
    {
        m_SourceDirectories.push_back({detail::normalize(directory), recursive});
    }

    void HotReloader::removeSourceDirectory(const std::string& directory)
    {
        const std::string wanted = detail::normalize(directory);
        for (std::size_t i = m_SourceDirectories.size(); i-- > 0;)
            if (m_SourceDirectories[i].path == wanted) m_SourceDirectories.erase(m_SourceDirectories.begin() + i);
    }

    void HotReloader::addIncludeDirectory(const std::string& d)
    {
        m_IncludeDirectories.push_back(detail::normalize(d));
    }
    void HotReloader::removeIncludeDirectory(const std::string& d)
    {
        detail::erase(m_IncludeDirectories, detail::normalize(d));
    }
    void HotReloader::addCompileOption(const std::string& option)
    {
        m_CompileOptions.push_back(option);
    }
    void HotReloader::removeCompileOption(const std::string& option)
    {
        detail::erase(m_CompileOptions, option);
    }
    void HotReloader::addLinkOption(const std::string& option)
    {
        m_LinkOptions.push_back(option);
    }
    void HotReloader::removeLinkOption(const std::string& option)
    {
        detail::erase(m_LinkOptions, option);
    }
    void HotReloader::setJobs(unsigned jobs)
    {
        m_Jobs = jobs;
    }
    void HotReloader::setCompiler(const std::string& compiler)
    {
        m_Compiler = compiler;
    }
    void HotReloader::setBuildCommand(const std::string& command, const std::string& library)
    {
        m_BuildCommand = command;
        m_BuildOutput = library;
    }
    void HotReloader::setBuildCommand(const std::string& command)
    {
        m_BuildCommand = command;
        m_BuildOutput.clear();
    }
    void HotReloader::patchProgram(const std::string& objectDirectory)
    {
#ifndef HRCPP_AGENT
        setenv("HRCPP_LIBRARY", "1", 1);
#endif
        // Absolute, so that a program which changes directory is still patched.
        char* absolute = realpath(objectDirectory.c_str(), nullptr);
        if (!absolute) detail::note("error: no such object directory: " + objectDirectory);
        m_ObjectDirectories.push_back(absolute ? std::string(absolute) : detail::normalize(objectDirectory));
        std::free(absolute);
    }
    bool HotReloader::loadConfig(const std::string& path)
    {
        detail::Config config;
        std::string error;
        if (!detail::readConfig(path, config, error)) return fail(error);
        for (const std::string& directory : config.watch)
            addSourceDirectory(directory);
        for (const std::string& extension : config.extensions)
            addWatchExtension(extension);
        m_Excluded.insert(m_Excluded.end(), config.excluded.begin(), config.excluded.end());
        for (const std::string& directory : config.objects)
            patchProgram(directory);
        if (!config.build.empty()) setBuildCommand(config.build);
        if (!config.objects.empty()) addWatchExtension(".c"); // compiled by the build, not by hrcpp
        return true;
    }
    void HotReloader::addWatchExtension(const std::string& extension)
    {
        m_Extensions += detail::withDot(extension) + " ";
    }
    void HotReloader::onReload(std::function<void(HotReloader&)> callback)
    {
        m_OnReload = std::move(callback);
    }

    // ---- Watching -----------------------------------------------------------------------------

    // shortcut: polls every file's time and size, less often for big trees; use inotify if saves are
    // noticed too slowly.
    HotReloader::Snapshot HotReloader::scan(const std::vector<SourceDirectory>& sources,
                                            const std::vector<std::string>& includes, const std::string& extensions,
                                            const std::vector<std::string>& excluded)
    {
        struct Pending
        {
            std::string path;
            bool recursive;
            bool headersOnly;
        };
        std::vector<Pending> pending;
        for (const SourceDirectory& source : sources)
            pending.push_back({source.path, source.recursive, false});
        for (const std::string& include : includes)
            pending.push_back({include, true, true});

        Snapshot files;
        while (!pending.empty())
        {
            const Pending current = pending.back();
            pending.pop_back();
            for (const detail::Entry& entry : detail::list(current.path))
            {
                const std::string name = entry.path.substr(entry.path.rfind('/') + 1);
                // Hidden ones are skipped, as the hrcpp command does.
                if (name[0] == '.' || std::find(excluded.begin(), excluded.end(), name) != excluded.end()) continue;
                if (entry.directory)
                {
                    if (current.recursive && !detail::isBuildTree(entry.path))
                        pending.push_back({entry.path, true, current.headersOnly});
                    continue;
                }
                const bool source = !current.headersOnly && (detail::isSource(entry.path) ||
                                                             detail::hasExtension(entry.path, extensions.c_str()));
                if (source || detail::isHeader(entry.path) || detail::isBuildFile(entry.path))
                    files[entry.path] = entry.stamp;
            }
        }
        return files;
    }

    // Off the caller's thread: a big tree must not stall a frame.
    void HotReloader::startScan()
    {
        const std::vector<SourceDirectory> sources = m_SourceDirectories;
        const std::vector<std::string> includes = m_IncludeDirectories;
        const std::string extensions = m_Extensions;
        const std::vector<std::string> excluded = m_Excluded;
        m_Scan = std::async(std::launch::async, [sources, includes, extensions, excluded]() -> ScanResult {
            const auto start = std::chrono::steady_clock::now();
            Snapshot files = scan(sources, includes, extensions, excluded);
            return {std::move(files), std::chrono::steady_clock::now() - start};
        });
    }

    bool HotReloader::update()
    {
        if (!m_ObjectDirectories.empty()) return updateProgram();
        if (m_Pending.valid())
        {
            if (m_Pending.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
            return load(m_Pending.get());
        }

        const auto now = std::chrono::steady_clock::now();
        if (!m_Scan.valid())
        {
            if (now >= m_NextScan) startScan();
            return false;
        }
        if (m_Scan.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;

        ScanResult result = m_Scan.get();
        Snapshot files = std::move(result.files);
        m_NextScan = now + detail::scanDelay(result.took, std::chrono::milliseconds(100));
        // Build only once two scans agree, so a half-saved file is not compiled.
        const bool stable = files == m_Seen;
        m_Seen = std::move(files);
        if (stable && m_Seen != m_Built) m_Pending = startBuild(m_Seen, true);
        return false;
    }

    bool HotReloader::build()
    {
        if (!m_ObjectDirectories.empty())
        {
            if (!attach()) return false;
            if (m_Pending.valid()) m_Pending.get();
            refreshModules();
            return load(startProgramPatch(!m_BuildCommand.empty() && m_Trigger.empty()).get()) || m_Error.empty();
        }
        if (m_Scan.valid()) m_Scan.get();
        if (m_Pending.valid()) m_Pending.get(); // outdated, rebuild from what is on disk now
        m_Seen = scan(m_SourceDirectories, m_IncludeDirectories, m_Extensions, m_Excluded);
        return load(startBuild(m_Seen, false).get());
    }

    // ---- Building -----------------------------------------------------------------------------

    std::future<HotReloader::BuildResult> HotReloader::startBuild(const Snapshot& files, bool patch)
    {
        m_Built = files;
        const std::string name = "module" + std::to_string(++m_Builds);
        if (!m_BuildCommand.empty()) return startBuildCommand(m_BuildDirectory + "/" + name);

        CompileJob job = makeCompileJob(files, patch);
        job.name = name;
        Cache* cache = &m_Cache;
        return std::async(std::launch::async, [job, cache]() { return compileAndLink(job, *cache); });
    }

    std::future<HotReloader::BuildResult> HotReloader::startBuildCommand(const std::string& base)
    {
        const std::string command = m_BuildCommand, output = m_BuildOutput;
        return std::async(std::launch::async, [base, command, output]() -> BuildResult {
            const std::string library = base + ".so", log = base + ".log";
            const bool built = detail::execute({"/bin/sh", "-c", command}, log);
            const std::string messages = detail::readFile(log);
            std::remove(log.c_str());
            if (!built) return {false, library, messages, 0, false, false, Snapshot(), "", {}, {}, {}, {}, {}};

            // A copy under a new name: the loader would hand back the old library for the same file.
            std::ifstream from(output, std::ios::binary);
            if (!from || !(std::ofstream(library, std::ios::binary) << from.rdbuf()))
                return {false,      library, "the build command did not produce " + output,
                        0,          false,   false,
                        Snapshot(), "",      {},
                        {},         {},      {},
                        {}};
            return {true, library, "", 0, false, false, Snapshot(), "", {}, {}, {}, {}, {}};
        });
    }

    std::string HotReloader::compileFlags() const
    {
        std::ostringstream flags;
        flags << detail::standardFlag() << "\n-g -fPIC\n";
        // Without this GCC pins the library in memory and keeps the old inline statics.
        if (m_Compiler.find("clang") == std::string::npos) flags << "-fno-gnu-unique\n";
        flags << detail::quote("-DHR_EXPORT=extern \"C\" __attribute__((visibility(\"default\")))") << '\n';
        for (const std::string& directory : m_IncludeDirectories)
            flags << "-I" << detail::quote(directory) << '\n';
        for (const std::string& option : m_CompileOptions)
            flags << option << '\n';
        // Last, to win over the options: room for a jump, and no calls that bypass it.
        if (m_Patching)
        {
            flags << "-fpatchable-function-entry=16\n-fno-inline\n";
            flags << "-gdwarf-4\n"; // an old readelf cannot read Clang's newer default
                                    // Clang before 11 has no such flag, and keeps calls interposable anyway.
#if !defined(__clang__) || __clang_major__ >= 11
            flags << "-fsemantic-interposition\n";
#endif
        }
        return flags.str();
    }

    HotReloader::CompileJob HotReloader::makeCompileJob(const Snapshot& files, bool patch) const
    {
        CompileJob job;
        std::istringstream words(m_Compiler);
        for (std::string word; words >> word;)
            job.compiler.push_back(word);
        if (job.compiler.empty()) job.compiler.push_back(HRCPP_COMPILER);

        job.files = files;
        job.flags = compileFlags();
        for (const std::string& option : m_LinkOptions)
            job.linkOptions += option + '\n';
        job.directory = m_BuildDirectory;
        job.jobs = m_Jobs ? m_Jobs : std::max(1u, std::thread::hardware_concurrency());
        job.patchable = m_Patching;
        job.patch = patch && m_Patching && m_Patchable;
        return job;
    }

    HotReloader::BuildResult HotReloader::compileAndLink(const CompileJob& job, Cache& cache)
    {
        BuildResult result = {false,      job.directory + "/" + job.name + ".so",
                              "",         0,
                              job.patch,  job.patchable,
                              Snapshot(), "",
                              {},         {},
                              {},         {},
                              {}};
        const std::vector<std::pair<std::string, Object*>> stale = findStaleObjects(job, cache);
        if (cache.objects.empty())
        {
            result.log = "no source files found";
            return result;
        }
        result.compiled = static_cast<int>(stale.size());
        // What the loaded code expects, read before the compiler overwrites it.
        std::vector<std::string> previous;
        for (const auto& object : stale)
            if (job.patch && object.second->loaded) previous.push_back(object.second->path);
        detail::Layouts before, after;
        bool readable = true;
        for (const detail::TypesRead& read : detail::readAllLayouts(previous, job.jobs))
        {
            readable = readable && read.ok;
            for (const auto& type : read.layouts)
                before[type.first].insert(type.second.begin(), type.second.end());
        }
        result.log = compileObjects(job, stale);
        if (!result.log.empty()) return result;

        CompileJob whole = job;
        if (job.patch)
        {
            std::vector<std::string> current;
            for (const auto& object : stale)
                current.push_back(object.second->path);
            for (const detail::TypesRead& read : detail::readAllLayouts(current, job.jobs))
                for (const auto& type : read.layouts)
                    after[type.first].insert(type.second.begin(), type.second.end());
            if (!readable || !detail::changedLayout(before, after).empty())
            {
                whole.patch = result.patch = false; // new code must not run on old data
            }
        }
        if (whole.patch)
        {
            bool anythingNew = false;
            for (const auto& object : cache.objects)
                anythingNew = anythingNew || !object.second.loaded;
            if (!anythingNew)
            {
                result.ok = true;
                result.library.clear();
                return result;
            }
        }
        result.ok = link(whole, cache, result.library, result.log);
        return result;
    }

    // Keeps the cache in step with the sources, and returns those that must be compiled.
    std::vector<std::pair<std::string, HotReloader::Object*>> HotReloader::findStaleObjects(const CompileJob& job,
                                                                                            Cache& cache)
    {
        const std::string flags = job.compiler.back() + '\n' + job.flags;
        if (cache.flags != flags) cache.objects.clear();
        cache.flags = flags;

        std::map<std::string, Object> objects; // drops the objects of deleted sources
        for (const auto& file : job.files)
        {
            if (!detail::isSource(file.first)) continue;
            Object& object = objects[file.first] = cache.objects[file.first];
            if (object.path.empty()) object.path = job.directory + "/object" + std::to_string(++cache.created) + ".o";
        }
        cache.objects.swap(objects);

        std::vector<std::pair<std::string, Object*>> stale;
        for (auto& entry : cache.objects)
        {
            Object& object = entry.second;
            bool changed = object.dependencies.empty();
            for (const auto& dependency : object.dependencies)
            {
                detail::Stamp now;
                changed = changed || !detail::stampOf(dependency.first, now) || now != dependency.second;
            }
            if (changed) stale.emplace_back(entry.first, &object);
        }
        return stale;
    }

    // In parallel; returns the compiler's messages for the files that failed.
    std::string HotReloader::compileObjects(const CompileJob& job,
                                            const std::vector<std::pair<std::string, Object*>>& stale)
    {
        std::vector<std::string> errors(stale.size());
        std::atomic<std::size_t> next(0);
        auto work = [&]() {
            for (std::size_t i; (i = next++) < stale.size();)
                compileObject(job, stale[i].first, *stale[i].second, errors[i]);
        };
        std::vector<std::thread> threads;
        for (std::size_t i = 1; i < std::min<std::size_t>(job.jobs, stale.size()); ++i)
            threads.emplace_back(work);
        work();
        for (std::thread& thread : threads)
            thread.join();

        std::string failures;
        for (const std::string& error : errors)
            failures += error;
        return failures;
    }

    void HotReloader::compileObject(const CompileJob& job, const std::string& source, Object& object,
                                    std::string& error)
    {
        const std::string response = object.path + ".rsp";
        const std::string log = object.path + ".log";
        const std::string rule = object.path + ".d";
        std::ofstream(response) << job.flags << "-c\n-MD\n-MF " << detail::quote(rule) << "\n-o "
                                << detail::quote(object.path) << '\n'
                                << detail::quote(source) << '\n';
        detail::Stamp start = {0, 0}; // the file system's own clock
        const bool started = detail::stampOf(response, start);
        object.dependencies.clear();
        object.loaded = false;
        if (!detail::invoke(job.compiler, response, log))
        {
            error = detail::readFile(log);
            return;
        }
        for (const std::string& path : detail::parseDependencies(detail::readFile(rule)))
        {
            // Watched files keep their pre-build stamp, so a later edit shows next time.
            const auto watched = job.files.find(path);
            if (watched != job.files.end())
            {
                object.dependencies[path] = watched->second;
                continue;
            }
            detail::Stamp stamp;
            // Unwatched and edited while compiling: forget everything, so it is compiled again.
            if (!started || !detail::stampOf(path, stamp) || stamp.modified >= start.modified)
            {
                object.dependencies.clear();
                return;
            }
            object.dependencies[path] = stamp;
        }
    }

    bool HotReloader::link(const CompileJob& job, const Cache& cache, const std::string& library, std::string& log)
    {
        const std::string response = job.directory + "/" + job.name + ".rsp";
        const std::string output = job.directory + "/" + job.name + ".log";
        {
            std::ofstream arguments(response);
            arguments << job.flags << "-shared\n-o " << detail::quote(library) << '\n';
            // A patch holds only what is not running yet.
            for (const auto& object : cache.objects)
                if (!job.patch || !object.second.loaded) arguments << detail::quote(object.second.path) << '\n';
            if (job.patch)
            {
                // A patch's constructors run on the module's globals; do not destroy those twice.
                const std::string atexit = job.directory + "/atexit.cpp";
                std::ofstream(atexit) << "extern \"C\" __attribute__((visibility(\"hidden\"))) int "
                                         "__wrap___cxa_atexit(void (*)(void*), void*, void*) { return 0; }\n";
                arguments << detail::quote(atexit) << "\n-Wl,--wrap=__cxa_atexit\n";
            }
            else if (job.patchable)
                arguments << "-Wl,-Bsymbolic\n"; // the module binds its calls to itself
            arguments << job.linkOptions;
        }
        const bool ok = detail::invoke(job.compiler, response, output);
        log = detail::readFile(output);
        std::remove(response.c_str()); // one per build: they would pile up
        std::remove(output.c_str());
        return ok;
    }

    // ---- Patching the running program ----------------------------------------------------------

    HotReloader::Snapshot HotReloader::scanObjects(const std::vector<std::string>& directories)
    {
        Snapshot files;
        std::vector<std::string> pending = directories;
        while (!pending.empty())
        {
            const std::string directory = pending.back();
            pending.pop_back();
            for (const detail::Entry& entry : detail::list(directory))
                if (entry.directory)
                    pending.push_back(entry.path);
                else if (detail::hasExtension(entry.path, " .o "))
                    files[entry.path] = entry.stamp;
        }
        return files;
    }

    // Records what is running now: the functions and globals, and the object files behind them.
    bool HotReloader::attach()
    {
        if (m_Attached) return true;
        if (m_AttachFailed) return false; // said once
#ifdef __x86_64__
        m_Types = std::make_shared<detail::ProgramTypes>();
        m_Reading = std::make_shared<std::shared_future<void>>(
            std::async(std::launch::deferred, []() {}).share()); // nothing to wait for yet
        dl_iterate_phdr(detail::loaderCount, &m_ModulesSeen);
        const std::size_t patchable = addModules(false);
        if (!patchable)
        {
            m_AttachFailed = true;
            return fail("this program has no replaceable functions: build all of it with "
                        "-fpatchable-function-entry=16 (make -B) and keep its symbols");
        }
        // Tells a helper loaded by the hrcpp command that the program does its own patching.
        const char* trigger = std::getenv("HRCPP_TRIGGER");
        m_Trigger = trigger ? trigger : "";
        if (!m_Trigger.empty())
        {
            detail::stampOf(m_Trigger, m_TriggerSeen);
            m_RestartsSeen = std::atoi(detail::readFile(m_Trigger).c_str());
        }
        m_Applied = m_Objects = scanObjects(m_ObjectDirectories);
        m_Seen = m_Built = scan(m_SourceDirectories, m_IncludeDirectories, m_Extensions, m_Excluded);
        // What each object file starts with, to compare a rebuilt one against.
        {
            const std::shared_ptr<detail::ProgramTypes> types = m_Types;
            const std::shared_future<void> previous = *m_Reading;
            const Snapshot objects = m_Objects;
            *m_Reading = std::async(std::launch::async, [types, previous, objects]() {
                             previous.wait();
                             std::string direct;
                             for (const auto& object : objects)
                             {
                                 detail::Starts& starts = types->starts[object.first];
                                 starts = detail::readStarts(object.first);
                                 if (direct.empty() && starts.count("!")) direct = object.first;
                             }
                             detail::constructed(types->starts, types->calls); // now, not at the first edit
                             if (!direct.empty())                              // said now, not at the first edit
                                 detail::note("error: " + direct +
                                              " was built without -fPIC (does -fPIE follow it?), so a change to "
                                              "it restarts the program instead of patching it");
                         }).share();
        }
        m_Attached = true;
        detail::note("attached: " + std::to_string(patchable) + " replaceable functions, watching " +
                     std::to_string(m_Objects.size()) + " object files");
        return true;
#else
        return fail("patching needs x86-64");
#endif
    }

    // Registers the loaded binaries not seen before, and starts reading their types. Returns how many
    // functions they offer for replacing.
    std::size_t HotReloader::addModules(bool late)
    {
        std::size_t patchable = 0;
#ifdef __x86_64__
        std::vector<detail::Module> modules;
        dl_iterate_phdr(detail::addModule, &modules);
        std::vector<std::pair<int, std::string>> binaries;
        for (const detail::Module& module : modules)
        {
            const std::string& path = module.path;
            bool known = false;
            for (const LoadedModule& old : m_Modules)
                known = known || (old.path == path && old.base == module.base);
            if (known) continue;
            const bool program = path == "/proc/self/exe";
            m_Modules.push_back({path, module.base, path, 0, ++m_LastModule, false, late});
            LoadedModule& added = m_Modules.back();
            // System libraries are never patched, and neither are hrcpp's own patches.
            if (path.compare(0, 5, "/lib/") == 0 || path.compare(0, 7, "/lib64/") == 0 ||
                path.compare(0, 9, "/usr/lib/") == 0 || path.compare(0, m_BuildDirectory.size(), m_BuildDirectory) == 0)
                continue;
            // Held while it is read, so that the program cannot close it under us.
            void* const held = program ? nullptr : dlopen(path.c_str(), RTLD_NOW | RTLD_NOLOAD);
            if (!program && !held) continue;
            struct stat info = {};
            added.inode = detail::mappedInode(module.base + 1);
            if (!program && (stat(path.c_str(), &info) != 0 || added.inode != info.st_ino))
            {
                detail::note("not patching " + path + ": the file changed since it was loaded");
                dlclose(held);
                continue;
            }
            const std::vector<detail::Symbol> symbols = detail::readSymbols(path);
            for (const detail::Symbol& symbol : symbols) // system libraries have no room for jumps
                added.ours =
                    added.ours || (symbol.function && detail::hasRoomForJump(module.base + symbol.value, symbol.size));
            if (added.ours)
            {
                // Absolute, for a program that changes directory while its types are read.
                if (char* file = realpath(path.c_str(), nullptr))
                {
                    added.file = file;
                    std::free(file);
                    detail::stampOf(added.file, m_Binaries[added.file]);
                }
                if (program) m_Program = added.file;
                // By process id: the program as it is running, even once the build has replaced it.
                binaries.emplace_back(added.id, program ? "/proc/" + std::to_string(getpid()) + "/exe" : added.file);
                std::size_t count = 0;
                for (const detail::Symbol& symbol : symbols)
                {
                    const std::uintptr_t address = module.base + symbol.value;
                    const bool room = symbol.function && detail::hasRoomForJump(address, symbol.size);
                    count += room;
                    if (symbol.strong) m_Strong[symbol.key].insert(added.id);
                    if (!symbol.function)
                    {
                        m_Data.insert({symbol.key, {address, symbol.size, false, added.id}});
                        continue;
                    }
                    // Static functions of same-named files cannot be told apart.
                    if (symbol.key.find('\n') != std::string::npos)
                        for (const CodeRange& copy : m_Functions[symbol.key])
                            if (copy.module == added.id) m_Ambiguous.insert(symbol.key);
                    m_Functions[symbol.key].push_back({address, symbol.size, room, added.id});
                }
                patchable += count;
                if (late)
                    detail::note("loaded " + added.file + ": " + std::to_string(count) + " replaceable functions");
            }
            if (held) dlclose(held);
        }
        if (binaries.empty()) return patchable;
        const std::set<int> closed = m_Closed;
        m_Closed.clear();
        const std::shared_ptr<detail::ProgramTypes> types = m_Types;
        const std::shared_future<void> previous = *m_Reading;
        *m_Reading = std::async(std::launch::async, [binaries, closed, types, previous]() {
                         previous.wait();
                         const auto start = std::chrono::steady_clock::now();
                         for (int id : closed)
                         {
                             types->layouts.erase(id);
                             types->units.erase(id);
                             types->sources.erase(id);
                         }
                         std::size_t count = 0;
                         for (const auto& binary : binaries)
                         {
                             std::vector<detail::Unit>& units = types->units[binary.first];
                             detail::readLayouts(binary.second, types->layouts[binary.first], &units, &types->broken,
                                                 std::thread::hardware_concurrency());
                             for (const detail::Unit& unit : units)
                                 types->sources[binary.first].insert(unit.source);
                             count += types->layouts[binary.first].size();
                         }
                         const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - start);
                         detail::note("read " + std::to_string(count) + " types of the program in " +
                                      std::to_string(took.count()) + " ms");
                     }).share();
#else
        (void)late;
#endif
        return patchable;
    }

    // Nothing of a closed library may be written to again: its memory is gone.
    void HotReloader::forgetModule(int id)
    {
        for (auto function = m_Functions.begin(); function != m_Functions.end();)
        {
            std::vector<CodeRange>& copies = function->second;
            copies.erase(
                std::remove_if(copies.begin(), copies.end(), [id](const CodeRange& copy) { return copy.module == id; }),
                copies.end());
            if (copies.empty())
                function = m_Functions.erase(function);
            else
                ++function;
        }
        for (auto data = m_Data.begin(); data != m_Data.end();)
            if (data->second.module == id)
                data = m_Data.erase(data);
            else
                ++data;
        for (auto& name : m_Strong)
            name.second.erase(id);
        m_Closed.insert(id);
        if (m_Types) m_Types->patched.erase(id);
    }

    // Notices the plugins the program has opened or closed since the last look.
    void HotReloader::refreshModules()
    {
#ifdef __x86_64__
        std::uint64_t count = 0;
        dl_iterate_phdr(detail::loaderCount, &count);
        if (count == m_ModulesSeen) return;
        m_ModulesSeen = count;
        std::vector<detail::Module> modules;
        dl_iterate_phdr(detail::addModule, &modules);
        for (std::size_t i = m_Modules.size(); i-- > 0;)
        {
            const LoadedModule& old = m_Modules[i];
            bool present = false;
            for (const detail::Module& module : modules)
                present = present || (module.path == old.path && module.base == old.base);
            // The same name at the same place may still be another file, opened again.
            if (present && (!old.ours || !old.late || detail::mappedInode(old.base + 1) == old.inode)) continue;
            if (old.ours)
            {
                detail::note("unloaded " + old.file);
                forgetModule(old.id);
                m_Binaries.erase(old.file);
            }
            m_Modules.erase(m_Modules.begin() + i);
        }
        addModules(true);
#endif
    }

    // Links the object files that differ from the running code, after the build command if asked.
    std::future<HotReloader::BuildResult> HotReloader::startProgramPatch(bool runBuildCommand, bool restartAfter)
    {
        m_PatchStarted = std::chrono::steady_clock::now();
        CompileJob job = makeCompileJob(Snapshot(), false);
        job.name = "patch" + std::to_string(++m_Builds);
        job.flags = "-fPIC\n";
        job.patch = job.patchable = true;
        const std::string command = !runBuildCommand ? ""
                                    : restartAfter   ? detail::fullRebuild(m_BuildCommand)
                                                     : m_BuildCommand;
        const std::vector<std::string> directories = m_ObjectDirectories;
        std::vector<std::pair<int, std::string>> binaries; // loaded and built for patching
        bool plugins = false;
        for (const LoadedModule& module : m_Modules)
            if (module.ours)
            {
                binaries.emplace_back(module.id, module.file);
                plugins = plugins || module.late;
            }
        // A plugin's patch calls its own functions, not same-named ones of another plugin.
        if (plugins) job.linkOptions += "-Wl,-Bsymbolic-functions\n";
        const Snapshot applied = m_Applied;
        const std::shared_future<void> reading = *m_Reading;
        const std::shared_ptr<detail::ProgramTypes> program = m_Types; // only one patch is made at a time
        return std::async(
            std::launch::async,
            [job, command, directories, binaries, applied, reading, program, restartAfter]() -> BuildResult {
                BuildResult result = {false, "", "", 0, true, true, Snapshot(), "", {}, {}, {}, {}, {}};
                if (!command.empty())
                {
                    const std::string log = job.directory + "/" + job.name + ".build";
                    const bool built = detail::execute({"/bin/sh", "-c", command}, log);
                    result.log = detail::readFile(log);
                    std::remove(log.c_str());
                    if (!built) return result;
                }
                if (restartAfter)
                {
                    result.ok = true;
                    result.restart = "the build files changed";
                    return result;
                }
                Cache changed;
                result.objects = scanObjects(directories);
                for (const auto& object : result.objects)
                {
                    const auto before = applied.find(object.first);
                    if (before == applied.end() || before->second != object.second)
                        changed.objects[object.first] = {object.first, Snapshot(), false};
                }
                result.compiled = static_cast<int>(changed.objects.size());
                result.ok = true;
                if (changed.objects.empty()) return result;
                reading.wait();
                std::vector<std::string> paths;
                for (const auto& object : changed.objects)
                    paths.push_back(object.first);
                std::vector<detail::TypesRead> read = detail::readAllLayouts(paths, job.jobs);
                std::vector<std::pair<std::string, detail::Unit>> rebuilt;
                std::map<std::string, detail::Layouts> typesOf;
                for (std::size_t i = 0; i < paths.size(); ++i)
                {
                    if (program->broken || !read[i].ok || read[i].units.empty())
                    {
                        result.restart = "cannot read the types: compile with -g (with Clang, -gdwarf-4 too)";
                        return result;
                    }
                    rebuilt.emplace_back(paths[i], read[i].units.front());
                    typesOf[paths[i]].swap(read[i].layouts);
                }
                std::set<std::string> linked; // names of the sources of the rebuilt binaries
                std::map<int, std::set<std::string>> linkedBy;
                for (const auto& binary : binaries)
                {
                    detail::readSymbols(binary.second, &linkedBy[binary.first]);
                    linked.insert(linkedBy[binary.first].begin(), linkedBy[binary.first].end());
                }
                detail::Layouts layouts; // of what is loaded now
                std::vector<detail::Unit> units;
                for (const auto& binary : binaries)
                {
                    for (const detail::Layouts* known :
                         {&program->layouts[binary.first], &program->patched[binary.first]})
                        for (const auto& type : *known)
                            layouts[type.first].insert(type.second.begin(), type.second.end());
                    const std::vector<detail::Unit>& more = program->units[binary.first];
                    units.insert(units.end(), more.begin(), more.end());
                }
                const std::vector<std::string> own = detail::ownObjects(rebuilt, units, linked);
                for (const std::string& object : own)
                    for (const auto& built : rebuilt)
                    {
                        if (built.first != object) continue;
                        const std::string& source = built.second.source;
                        bool found = false;
                        for (const auto& binary : binaries)
                            if (program->sources[binary.first].count(source))
                            {
                                result.targets.insert(binary.first);
                                found = true;
                            }
                        for (const auto& binary : binaries) // a new file: where it is linked now
                            if (!found && linkedBy[binary.first].count(source.substr(source.rfind('/') + 1)))
                                result.targets.insert(binary.first);
                    }
                result.compiled = static_cast<int>(own.size());
                if (own.empty()) return result; // only tests or tools were rebuilt
                Cache patch;
                for (const std::string& object : own)
                {
                    const std::string type = detail::changedLayout(layouts, typesOf[object]);
                    if (!type.empty())
                    {
                        result.restart = "the layout of " + type + " changed";
                        return result;
                    }
                    for (const auto& added : typesOf[object])
                        result.types[added.first].insert(added.second.begin(), added.second.end());
                    patch.objects[object] = changed.objects[object];
                }
                const std::set<std::string> constructs = detail::constructed(program->starts, program->calls);
                for (const std::string& object : own)
                {
                    detail::Starts& now = result.starts[object] = detail::readStarts(object);
                    const detail::Starts& before = program->starts[object];
                    for (const auto& function : now)
                    {
                        const auto old = before.find(function.first);
                        if (function.first[0] == '=' && old != before.end() && old->second != function.second)
                            result.changed.insert(function.first.substr(1));
                    }
                    for (const auto& function : now)
                    {
                        const char mark = function.first[0];
                        const bool startup = detail::isStartup(function.first) && !before.count(function.first);
                        if (startup) result.restart = "how a global is initialised changed";
                        if (mark != '~' && mark != '%') continue;
                        const std::string key = function.first.substr(1);
                        const std::string bare = "=" + key.substr(key.find('\n') + 1);
                        const auto old = before.find(bare);
                        if (old != before.end() && old->second == now.at(bare))
                            result.kept.insert(key);
                        else if (result.restart.empty())
                            result.restart = mark == '%' ? "a function with hidden visibility changed (build with "
                                                           "-fvisibility=default)"
                                                         : "a changed function uses a variable only its file can see";
                    }
                    if (!result.restart.empty()) return result;
                    const std::string name = detail::changedStart(before, now, constructs);
                    if (name.empty()) continue;
                    result.restart = name == "main" ? "main changed, and it is already running"
                                     : detail::isStartup(name) || name[0] == '@'
                                         ? "how a global is initialised changed"
                                         : "the starting value of " + name + " changed";
                    return result;
                }
                result.library = job.directory + "/" + job.name + ".so";
                if (!link(job, patch, result.library, result.log))
                    result.restart = "the patch did not link: " + result.log; // the build itself succeeded
                return result;
            });
    }

    // True once after the program or one of its libraries was written anew.
    bool HotReloader::binariesChanged()
    {
        bool changed = false;
        for (auto& binary : m_Binaries)
        {
            detail::Stamp stamp;
            if (detail::stampOf(binary.first, stamp) && stamp != binary.second)
            {
                binary.second = stamp;
                changed = true;
            }
        }
        return changed;
    }

    // Starts the rebuilt program in place of this one: same process id, same arguments. If it has
    // `extern "C" void hrcpp_save(const char* file)`, that is called first, and the new run finds
    // the file named in the environment variable HRCPP_STATE.
    bool HotReloader::restartProgram()
    {
        detail::note("restarting: " + m_RestartReason);
        m_RestartReason.clear();
        std::string bytes = detail::readBinary("/proc/self/cmdline");
        std::vector<char*> arguments;
        for (std::size_t i = 0; i < bytes.size(); i += std::strlen(&bytes[i]) + 1)
            arguments.push_back(&bytes[i]);
        arguments.push_back(nullptr);

        using Save = void (*)(const char*);
        const Save save = reinterpret_cast<Save>(dlsym(RTLD_DEFAULT, "hrcpp_save"));
        if (save)
        {
            const char* temp = std::getenv("TMPDIR");
            std::string file = std::string(temp && *temp ? temp : "/tmp") + "/hrcpp-state-XXXXXX";
            const int created = mkstemp(&file[0]);
            if (created < 0) return fail("cannot create a file for the state");
            close(created);
            save(file.c_str());
            setenv("HRCPP_STATE", file.c_str(), 1);
        }
        // The new run must not inherit this one's open files and sockets.
        for (const detail::Entry& entry : detail::list("/proc/self/fd"))
        {
            const int file = std::atoi(entry.path.substr(entry.path.rfind('/') + 1).c_str());
            if (file > 2) fcntl(file, F_SETFD, FD_CLOEXEC);
        }
        std::fflush(nullptr);
        detail::removeTree(m_BuildDirectory);
        if (!m_StartDirectory.empty() && chdir(m_StartDirectory.c_str()) != 0)
            detail::note("error: cannot return to " + m_StartDirectory);
        execv(m_Program.c_str(), arguments.data());
        mkdir(m_BuildDirectory.c_str(), 0700);
        return fail("cannot restart " + m_Program + ": " + std::strerror(errno));
    }

    // What makes a patch due: the hrcpp command finished a build, or our own build command is
    // needed for changed sources, or the object files changed and then stayed put.
    bool HotReloader::updateProgram()
    {
        if (!attach()) return false;
        if (m_Pending.valid())
        {
            if (m_Pending.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
            return load(m_Pending.get());
        }
        refreshModules();

        const auto now = std::chrono::steady_clock::now();
#ifdef __x86_64__
        if (!m_Replaced.empty() && now >= m_ReplacedCheck && m_RestartReason.empty())
        {
            const std::string name = detail::stillRunning(m_Replaced);
            m_Replaced.clear();
            if (!name.empty()) // such as a loop that never returns: the new code would never run
            {
                m_RestartReason = "a thread is still running the old " + name;
                return restartProgram();
            }
        }
#endif
        if (!m_RestartReason.empty())
        {
            // With a build command the program is ready; a build tool of its own may still be linking.
            const bool built = !m_Trigger.empty() || !m_BuildCommand.empty();
            detail::Stamp stamp;
            const bool linked = detail::stampOf(m_Program, stamp) && stamp != m_Binaries[m_Program];
            if (linked) m_Binaries[m_Program] = stamp, m_RestartSince = now, m_ExpectRelink = true;
            const auto waited = now - m_RestartSince;
            if (built || (m_ExpectRelink && waited > std::chrono::seconds(1)) || waited > std::chrono::seconds(30))
                return restartProgram();
            return false;
        }
        if (!m_Trigger.empty())
        {
            detail::Stamp stamp;
            if (detail::stampOf(m_Trigger, stamp) && stamp != m_TriggerSeen)
            {
                m_TriggerSeen = stamp;
                const int restarts = std::atoi(detail::readFile(m_Trigger).c_str());
                if (restarts > m_RestartsSeen)
                {
                    m_RestartsSeen = restarts;
                    m_RestartReason = "the build files changed";
                    m_RestartSince = now;
                }
                else
                    m_Pending = startProgramPatch(false);
            }
            return false;
        }
        if (now < m_NextScan) return false;
        const bool building = !m_BuildCommand.empty();
        // shortcut: scans on the caller's thread, at most 5 times a second; move it off if it stalls frames.
        Snapshot files = building ? scan(m_SourceDirectories, m_IncludeDirectories, m_Extensions, m_Excluded)
                                  : scanObjects(m_ObjectDirectories);
        const auto after = std::chrono::steady_clock::now();
        m_NextScan = after + detail::scanDelay(after - now, std::chrono::milliseconds(200));
        if (!building && files == m_Applied && binariesChanged())
        {
            if (m_ExpectRelink) // the link that follows the objects just patched in
                m_ExpectRelink = false;
            else
            {
                m_RestartReason = "the program was linked again";
                m_RestartSince = after;
                m_ExpectRelink = true;
            }
        }
        if (building)
        {
            const bool stable = files == m_Seen;
            m_Seen = std::move(files);
            if (stable && m_Seen != m_Built)
            {
                detail::note("changed " + detail::changes(m_Built, m_Seen) + "; building");
                bool buildFiles = false;
                for (const auto& file : m_Seen)
                {
                    const auto before = m_Built.find(file.first);
                    buildFiles = buildFiles || (detail::isBuildFile(file.first) &&
                                                (before == m_Built.end() || before->second != file.second));
                }
                m_Built = m_Seen;
                m_Pending = startProgramPatch(true, buildFiles);
            }
        }
        else if (files != m_Objects)
        {
            m_Objects = std::move(files);
            m_ObjectsSince = after;
        }
        else if (m_Objects != m_Applied && m_Objects != m_Built && after - m_ObjectsSince > std::chrono::seconds(1))
        {
            detail::note("rebuilt " + detail::changes(m_Applied, m_Objects));
            m_Built = m_Objects; // not again until something else changes
            m_Pending = startProgramPatch(false);
        }
        return false;
    }

    // ---- Loading ------------------------------------------------------------------------------

    bool HotReloader::fail(const std::string& message)
    {
        m_Error = message;
        detail::note("error: " + m_Error);
        return false;
    }

    void HotReloader::announceReload()
    {
        ++m_Version;
        m_Error.clear();
        if (m_OnReload) m_OnReload(*this);
    }

    bool HotReloader::load(const BuildResult& result)
    {
        m_Compiled = result.compiled;
        if (!result.ok) return fail("compile failed:\n" + result.log);
        if (!result.restart.empty())
        {
            m_RestartReason = result.restart;
            m_RestartSince = std::chrono::steady_clock::now();
            return false;
        }
        // Nothing recompiled, yet the program was linked anew: a new library, say.
        if (!m_ObjectDirectories.empty() && result.compiled == 0 && binariesChanged())
        {
            m_RestartReason = "the program was linked again";
            m_RestartSince = std::chrono::steady_clock::now();
        }
        if (result.library.empty()) // e.g. a file was deleted: nothing to redirect
        {
            if (!m_ObjectDirectories.empty()) m_Applied = result.objects;
            m_Error.clear();
            return false;
        }
        if (!m_ObjectDirectories.empty()) refreshModules(); // one may have closed while the build ran
        if (result.patch ? !applyPatch(result.library, result.targets, result.changed, result.kept)
                         : !swapModule(result))
            return false;
        if (m_Types) // a later change to what this patch brought must be noticed too
        {
            for (int id : result.targets)
                for (const auto& type : result.types)
                    m_Types->patched[id][type.first].insert(type.second.begin(), type.second.end());
            for (const auto& object : result.starts)
                m_Types->starts[object.first] = object.second;
        }
        for (auto& object : m_Cache.objects)
            object.second.loaded = true;
        if (!m_ObjectDirectories.empty())
        {
            m_Applied = result.objects;
            m_ExpectRelink = !binariesChanged(); // the build may still be linking
            const auto took = std::chrono::steady_clock::now() - m_PatchStarted;
            detail::note("patched " + std::to_string(result.compiled) + " object file(s) in " +
                         std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()) + " ms");
        }
        if (result.patch) announceReload(); // swapModule() announces while the old code is still loaded
        return true;
    }

    bool HotReloader::swapModule(const BuildResult& result)
    {
        void* library = dlopen(result.library.c_str(), RTLD_NOW | (result.patchable ? RTLD_GLOBAL : RTLD_LOCAL));
        if (!library)
        {
            const std::string reason = dlerror();
            std::remove(result.library.c_str());
            return fail(reason);
        }

        void* const previous = m_Library;
        const std::string previousPath = m_LibraryPath;
        std::vector<LoadedPatch> previousPatches;
        previousPatches.swap(m_Patches);
        std::vector<std::pair<std::uintptr_t, std::string>> previousOverwritten;
        previousOverwritten.swap(m_Overwritten); // old code stays patched while onReload runs

        m_Library = library;
        m_LibraryPath = result.library;
        m_Patchable = result.patchable;
        m_Functions.clear();
        m_Data.clear();
#ifdef __x86_64__
        if (m_Patchable)
        {
            const std::uintptr_t base = detail::loadAddress(library);
            for (const detail::Symbol& symbol : detail::readSymbols(result.library))
                if (symbol.function)
                    m_Functions[symbol.key].push_back({base + symbol.value, symbol.size,
                                                       detail::hasRoomForJump(base + symbol.value, symbol.size), 0});
                else
                    m_Data.insert({symbol.key, {base + symbol.value, symbol.size, false, 0}});
        }
#endif
        announceReload();
#ifdef __x86_64__
        detail::restore(previousOverwritten);
#endif
        if (previous)
        {
            dlclose(previous);
            std::remove(previousPath.c_str());
        }
        closePatches(previousPatches);
        return true;
    }

    void HotReloader::closePatches(std::vector<LoadedPatch>& patches)
    {
        for (std::size_t i = patches.size(); i-- > 0;) // newest first
        {
            dlclose(patches[i].handle);
            std::remove(patches[i].library.c_str());
        }
        patches.clear();
    }

    // The module first: its destructors may run code that lives in a patch.
    void HotReloader::unload()
    {
#ifdef __x86_64__
        detail::restore(m_Overwritten);
#endif
        if (m_Library) dlclose(m_Library);
        m_Library = nullptr;
        closePatches(m_Patches);
    }

    void* HotReloader::symbol(const char* name) const
    {
        void* found = m_Library ? dlsym(m_Library, name) : nullptr;
        for (std::size_t i = m_Patches.size(); !found && i-- > 0;) // names added by a patch
            found = dlsym(m_Patches[i].handle, name);
        return found;
    }

    // ---- Patching -----------------------------------------------------------------------------

    bool HotReloader::applyPatch(const std::string& library, const std::set<int>& targets,
                                 const std::set<std::string>& changed, const std::set<std::string>& kept)
    {
#ifdef __x86_64__
        const std::vector<detail::Symbol> symbols = detail::readSymbols(library);
        if (symbols.empty()) return fail("cannot patch: no symbol table (is the module being stripped?)");

        // The patch finds a plugin's globals only once the plugin is visible to everyone, and a
        // name that two binaries define would be looked up in the wrong one.
        std::set<int> plugins, open = targets;
        for (const LoadedModule& module : m_Modules)
            if (module.ours && module.late) plugins.insert(module.id);
        if (!plugins.empty())
        {
            std::set<std::string> names;
            detail::readSymbols(library, nullptr, &names);
            for (const std::string& name : names) // what the patch takes from elsewhere
                if (m_Strong.count(name)) open.insert(m_Strong[name].begin(), m_Strong[name].end());
            for (const detail::Symbol& symbol : symbols)
                if (!symbol.function && symbol.strong) names.insert(symbol.key);
            for (const std::string& name : names)
            {
                const auto found = m_Strong.find(name);
                if (found == m_Strong.end() || found->second.size() < 2) continue;
                for (int id : found->second)
                {
                    if (!plugins.count(id)) continue;
                    m_RestartReason = "two loaded libraries define " + name;
                    m_RestartSince = std::chrono::steady_clock::now();
                    return false;
                }
            }
        }

        // Loading a patch re-runs constructors on the globals it shares with the running code. Only
        // then are they saved: restoring would otherwise undo what other threads wrote meanwhile.
        const bool program = !m_ObjectDirectories.empty();
        if (program && !detail::dropInitializers(library)) return fail("cannot patch: cannot prepare the patch");
        const bool initializes = !program && detail::hasInitializers(library);
        std::vector<std::pair<std::uintptr_t, std::string>> saved;
        for (const detail::Symbol& symbol : symbols)
        {
            if (symbol.function) continue;
            const auto current = m_Data.find(symbol.key);
            if (current == m_Data.end()) continue;
            const CodeRange& variable = current->second;
            if (variable.size != symbol.size && !m_ObjectDirectories.empty())
            {
                m_RestartReason = "a global changed size";
                m_RestartSince = std::chrono::steady_clock::now();
                return false;
            }
            if (variable.size != symbol.size)
                return fail("cannot patch: " + symbol.key + " changed size; call build() to restart the module");
            if (symbol.writable && initializes)
                saved.emplace_back(variable.address,
                                   std::string(reinterpret_cast<const char*>(variable.address), variable.size));
        }

        std::vector<std::shared_ptr<void>> held; // and kept from closing until the jumps are in
        for (const LoadedModule& module : m_Modules)
            if (plugins.count(module.id) && open.count(module.id))
                if (void* one = dlopen(module.path.c_str(), RTLD_NOW | RTLD_NOLOAD | RTLD_GLOBAL))
                    held.emplace_back(one, dlclose);

        void* handle = dlopen(library.c_str(), RTLD_NOW | RTLD_GLOBAL);
        if (!handle && !m_ObjectDirectories.empty()) // e.g. it needs a library that is newly linked
        {
            m_RestartReason = std::string("cannot load the patch (") + dlerror() + ")";
            m_RestartSince = std::chrono::steady_clock::now();
            return false;
        }
        if (!handle) return fail(dlerror());
        for (const auto& value : saved)
            std::memcpy(reinterpret_cast<void*>(value.first), value.second.data(), value.second.size());
        m_Patches.push_back({handle, library});

        // The symbol table only has file names, so statics of same-named files are ambiguous.
        std::map<std::string, int> names;
        for (const auto& file : m_Built)
            if (detail::isSource(file.first)) ++names[file.first.substr(file.first.rfind('/') + 1)];

        const std::uintptr_t base = detail::loadAddress(handle);
        std::vector<detail::Write> writes;
        std::vector<std::pair<std::string, CodeRange>> added;
        for (const detail::Symbol& symbol : symbols)
        {
            const std::uintptr_t address = base + symbol.value;
            if (!symbol.function)
            {
                // keeps the first, which is in use
                m_Data.insert({symbol.key, {address, symbol.size, false, targets.empty() ? 0 : *targets.begin()}});
                continue;
            }
            const std::size_t separator = symbol.key.find('\n');
            const std::string name = symbol.key.substr(separator == std::string::npos ? 0 : separator + 1);
            // hrcpp never replaces itself while it is running. A function of the program that only
            // takes one of its types has its name too, and is told apart by having changed.
            if (name.find("5hrcpp") != std::string::npos && !changed.count(name) && m_Functions.count(symbol.key))
                continue;
            if (separator != std::string::npos &&
                (program ? m_Ambiguous.count(symbol.key) != 0 : names[symbol.key.substr(0, separator)] > 1))
                continue;
            if (kept.count(symbol.key)) continue; // unchanged, and it must go on using the running statics
            std::set<int> replaced;               // in the binaries this source was built into, not in namesakes
            for (const CodeRange& copy : m_Functions[symbol.key])
                if (copy.patchable && (!program || targets.count(copy.module)))
                {
                    detail::planRedirect(copy.address, copy.size, address, writes);
                    replaced.insert(copy.module);
                    if (changed.count(name)) m_Replaced.push_back({copy.address, copy.size, name});
                }
            if (replaced.empty()) replaced.insert(targets.empty() ? 0 : *targets.begin()); // a new function
            const bool room = detail::hasRoomForJump(address, symbol.size);
            for (int id : replaced)
                added.emplace_back(symbol.key, CodeRange{address, symbol.size, room, id});
        }
        for (const auto& function : added)
            m_Functions[function.first].push_back(function.second);
        m_ReplacedCheck = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        if (detail::commit(writes, m_Overwritten)) return true;
        const char* const why = "a thread would not pause, or the system does not allow writable code";
        if (!program) return fail(std::string("cannot patch: ") + why);
        m_RestartReason = why;
        m_RestartSince = std::chrono::steady_clock::now();
        return false;
#else
        (void)library;
        return fail("patching needs x86-64");
#endif
    }
} // namespace hrcpp
#endif // HRCPP_IMPLEMENTATION

// hrcpp: hot reload C++ code. Single header, C++11 and later, Linux.
//
// In exactly one .cpp of your program:
//     #define HRCPP_IMPLEMENTATION
//     #include "hrcpp.h"
// Code to be reloaded marks its entry points with HR_EXPORT and needs no include.
//
// Optional: #define HRCPP_COMPILER "g++-14" next to HRCPP_IMPLEMENTATION.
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
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace hrcpp
{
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
        template <typename Signature>
        Signature* function(const char* name) const
        {
            return reinterpret_cast<Signature*>(symbol(name));
        }

        int version() const { return m_Version; }            // successful loads so far
        int compiledFiles() const { return m_Compiled; }     // files the last build had to compile
        const std::string& error() const { return m_Error; } // empty after a successful load

    private:
        // modification time, size
        using Stamp = std::pair<std::uint64_t, std::uint64_t>;
        using Snapshot = std::map<std::string, Stamp>;
        using Directories = std::vector<std::pair<std::string, bool>>;

        struct Result
        {
            bool ok;
            std::string library;
            std::string log;
            int compiled;
            bool patch;     // the library holds only the recompiled files
            bool patchable; // built so that a later patch can be applied to it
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
        struct Job
        {
            std::vector<std::string> compiler;
            Snapshot files;          // as scanned before this build
            std::string flags;       // response file lines shared by compile and link
            std::string linkOptions;
            std::string directory;
            std::string name;
            unsigned jobs;
            bool patchable;
            bool patch;
        };

        static Snapshot scan(const Directories& sources, const std::vector<std::string>& includes,
                             const std::string& extensions);
        static Result run(const Job& job, Cache& cache);
        std::future<Result> compile(const Snapshot& files, bool patch);
        bool load(const Result& result);
        bool applyPatch(const std::string& library);
        bool fail(const std::string& message);
        void unload();

        Directories m_SourceDirectories;
        std::vector<std::string> m_IncludeDirectories;
        std::vector<std::string> m_CompileOptions;
        std::vector<std::string> m_LinkOptions;
        unsigned m_Jobs = 0;
        std::string m_Compiler;
        std::string m_BuildCommand;
        std::string m_BuildOutput;
        std::string m_Extensions = " "; // extra ones, space separated
        std::function<void(HotReloader&)> m_OnReload;

        std::string m_BuildDirectory;
        std::string m_LibraryPath;
        void* m_Library = nullptr;
        bool m_Patching = false;
        bool m_Patchable = false; // the running module accepts patches
        std::vector<std::pair<void*, std::string>> m_Patches;
        std::map<std::string, std::vector<std::pair<std::uintptr_t, std::size_t>>> m_Functions; // every copy
        std::map<std::string, std::pair<std::uintptr_t, std::size_t>> m_Data; // the copy in use
        std::vector<std::pair<std::uintptr_t, std::string>> m_Overwritten;    // code to put back
        int m_Builds = 0;
        int m_Version = 0;
        int m_Compiled = 0;
        std::string m_Error;

        Snapshot m_Built;
        Snapshot m_Seen;
        std::chrono::steady_clock::time_point m_NextScan;
        std::future<Snapshot> m_Scan;
        Cache m_Cache;
        std::future<Result> m_Pending;
    };
}
#endif // HRCPP_H

#if defined(HRCPP_IMPLEMENTATION) && !defined(HRCPP_IMPLEMENTATION_DONE)
#define HRCPP_IMPLEMENTATION_DONE

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <thread>

#include <dirent.h>
#include <dlfcn.h>
#include <elf.h>
#include <fcntl.h>
#include <link.h>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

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
            std::uint64_t time;
            std::uint64_t size;
        };

        inline std::string normalize(std::string path) // drop trailing slashes
        {
            while (path.size() > 1 && path[path.size() - 1] == '/') path.erase(path.size() - 1);
            return path;
        }

        inline std::uint64_t modified(const struct stat& info)
        {
            return std::uint64_t(info.st_mtim.tv_sec) * 1000000000u + std::uint64_t(info.st_mtim.tv_nsec);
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
                entries.push_back({path, S_ISDIR(info.st_mode),
                    modified(info),
                    std::uint64_t(info.st_size)});
            }
            closedir(handle);
            return entries;
        }

        inline std::string makeBuildDirectory()
        {
            // mkdtemp: private to this user, so nobody can plant a library we would load.
            const char* temp = std::getenv("TMPDIR");
            std::string name = normalize(temp && *temp ? temp : "/tmp") + "/hrcpp-XXXXXX";
            if (!mkdtemp(&name[0])) throw std::runtime_error("hrcpp: cannot create build directory " + name);
            return name;
        }

        inline void removeTree(const std::string& directory)
        {
            for (const Entry& entry : list(directory))
                if (entry.directory) removeTree(entry.path);
                else std::remove(entry.path.c_str());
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

        inline bool isSource(const std::string& path) { return hasExtension(path, " .cpp .cc .cxx "); }
        inline bool isHeader(const std::string& path) { return hasExtension(path, " .h .hpp .hh .hxx .inl .ipp "); }

        inline void erase(std::vector<std::string>& values, const std::string& value)
        {
            for (std::size_t i = values.size(); i-- > 0;)
                if (values[i] == value) values.erase(values.begin() + i);
        }

        // Modules are built with the host's C++ standard, so shared types keep one layout.
        inline bool stampOf(const std::string& path, std::pair<std::uint64_t, std::uint64_t>& stamp)
        {
            struct stat info;
            if (stat(path.c_str(), &info) != 0) return false;
            stamp = {modified(info), std::uint64_t(info.st_size)};
            return true;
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
                if (c == '\\' && (next == ' ' || next == '#')) word += rule[++i];
                else if (c == '$' && next == '$') word += rule[++i];
                else if (c == '\\' && next == '\n') continue;
                else if (c == ' ' || c == '\n')
                {
                    if (word.empty()) continue;
                    if (pastTarget) paths.push_back(word);
                    else pastTarget = word[word.size() - 1] == ':';
                    word.clear();
                }
                else word += c;
            }
            return paths;
        }

        // Runs a program with its output in log, and waits for it.
        inline bool execute(std::vector<std::string> words, const std::string& log)
        {
            std::vector<char*> argv;
            for (std::string& word : words) argv.push_back(&word[0]);
            argv.push_back(nullptr);

            posix_spawn_file_actions_t actions;
            posix_spawn_file_actions_init(&actions);
            posix_spawn_file_actions_addopen(&actions, 1, log.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
            posix_spawn_file_actions_adddup2(&actions, 1, 2);
            pid_t child = 0;
            const int error = posix_spawnp(&child, argv[0], &actions, nullptr, argv.data(), environ);
            posix_spawn_file_actions_destroy(&actions);
            if (error != 0)
            {
                std::ofstream(log) << "cannot run " << words[0] << '\n';
                return false;
            }
            int status = 0;
            if (waitpid(child, &status, 0) != child) return false;
            return WIFEXITED(status) && WEXITSTATUS(status) == 0;
        }

#ifdef __x86_64__
        struct Symbol
        {
            std::string key; // name, or "file\nname" for a file-local function
            std::uint64_t value;
            std::uint64_t size;
            bool function;
            bool writable;   // data that a constructor could overwrite
        };

        // Defined functions and global data of a library this process just linked.
        inline std::vector<Symbol> readSymbols(const std::string& path)
        {
            std::ifstream stream(path, std::ios::binary);
            const std::string file((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
            std::vector<Symbol> symbols;
            Elf64_Ehdr header;
            if (file.size() < sizeof header) return symbols;
            std::memcpy(&header, file.data(), sizeof header);
            std::vector<Elf64_Shdr> sections(header.e_shnum);
            if (header.e_shoff + sections.size() * sizeof(Elf64_Shdr) > file.size()) return symbols;
            std::memcpy(sections.data(), file.data() + header.e_shoff, sections.size() * sizeof(Elf64_Shdr));
            const char* sectionNames = file.data() + sections[header.e_shstrndx].sh_offset;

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
                    if (type == STT_FILE) source = name;
                    if (symbol.st_shndx == SHN_UNDEF || symbol.st_shndx >= sections.size()) continue;
                    if (type == STT_FUNC)
                    {
                        // Local functions only from our sources, never the C runtime's own.
                        if (local && !isSource(source)) continue;
                        symbols.push_back({local ? source + "\n" + name : name, symbol.st_value, symbol.st_size, true, false});
                    }
                    else if (type == STT_OBJECT && !local)
                    {
                        const std::string section = sectionNames + sections[symbol.st_shndx].sh_name;
                        const bool writable = (sections[symbol.st_shndx].sh_flags & SHF_WRITE) &&
                                              section.compare(0, 12, ".data.rel.ro") != 0;
                        symbols.push_back({name, symbol.st_value, symbol.st_size, false, writable});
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

        inline bool writeCode(std::uintptr_t address, const void* bytes, std::size_t count)
        {
            const std::uintptr_t page = static_cast<std::uintptr_t>(sysconf(_SC_PAGESIZE));
            const std::uintptr_t start = address & ~(page - 1);
            void* memory = reinterpret_cast<void*>(start);
            if (mprotect(memory, address + count - start, PROT_READ | PROT_WRITE | PROT_EXEC) != 0) return false;
            std::memcpy(reinterpret_cast<void*>(address), bytes, count);
            return mprotect(memory, address + count - start, PROT_READ | PROT_EXEC) == 0;
        }

        // Overwrites the start of a function with "jmp target". Modules are compiled with room for it.
        inline bool redirect(std::uintptr_t function, std::size_t size, std::uintptr_t target, Overwritten& undo)
        {
            const char* code = reinterpret_cast<const char*>(function);
            const std::size_t skip = size >= 4 && std::memcmp(code, "\xf3\x0f\x1e\xfa", 4) == 0 ? 4 : 0; // endbr64
            unsigned char jump[14] = {0xff, 0x25, 0, 0, 0, 0}; // jmp [rip+0], address follows
            std::memcpy(jump + 6, &target, sizeof target);
            if (size < skip + sizeof jump) return true; // not ours: every module function is longer
            const std::string original(code + skip, sizeof jump);
            if (!writeCode(function + skip, jump, sizeof jump)) return false;
            undo.emplace_back(function + skip, original);
            return true;
        }

        // Before unloading anything: no library may still jump into another.
        inline void restore(Overwritten& undo)
        {
            for (std::size_t i = undo.size(); i-- > 0;) writeCode(undo[i].first, undo[i].second.data(), undo[i].second.size());
            undo.clear();
        }
#endif

        // No shell, so no quoting.
        inline bool invoke(std::vector<std::string> compiler, const std::string& response, const std::string& log)
        {
            compiler.push_back("@" + response);
            return execute(compiler, log);
        }

        inline const char* standardFlag()
        {
            return __cplusplus > 202302L ? "-std=c++2c"
                 : __cplusplus > 202002L ? "-std=c++2b" // c++23, also known to older compilers
                 : __cplusplus > 201703L ? "-std=c++20"
                 : __cplusplus > 201402L ? "-std=c++17"
                 : __cplusplus > 201103L ? "-std=c++14"
                                         : "-std=c++11";
        }
    }

    HotReloader::HotReloader() : m_Compiler(HRCPP_COMPILER), m_BuildDirectory(detail::makeBuildDirectory()) {}

    HotReloader::~HotReloader()
    {
        if (m_Scan.valid()) m_Scan.wait();
        if (m_Pending.valid()) m_Pending.wait();
        unload();
        detail::removeTree(m_BuildDirectory);
    }

    // The module first: its destructors may run code that lives in a patch.
    void HotReloader::unload()
    {
#ifdef __x86_64__
        detail::restore(m_Overwritten);
#endif
        if (m_Library) dlclose(m_Library);
        m_Library = nullptr;
        for (std::size_t i = m_Patches.size(); i-- > 0;)
        {
            dlclose(m_Patches[i].first);
            std::remove(m_Patches[i].second.c_str());
        }
        m_Patches.clear();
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

    void HotReloader::addSourceDirectory(const std::string& directory, bool recursive)
    {
        m_SourceDirectories.emplace_back(detail::normalize(directory), recursive);
    }

    void HotReloader::removeSourceDirectory(const std::string& directory)
    {
        const std::string wanted = detail::normalize(directory);
        for (std::size_t i = m_SourceDirectories.size(); i-- > 0;)
            if (m_SourceDirectories[i].first == wanted) m_SourceDirectories.erase(m_SourceDirectories.begin() + i);
    }

    void HotReloader::addIncludeDirectory(const std::string& d) { m_IncludeDirectories.push_back(detail::normalize(d)); }
    void HotReloader::removeIncludeDirectory(const std::string& d) { detail::erase(m_IncludeDirectories, detail::normalize(d)); }
    void HotReloader::addCompileOption(const std::string& option) { m_CompileOptions.push_back(option); }
    void HotReloader::removeCompileOption(const std::string& option) { detail::erase(m_CompileOptions, option); }
    void HotReloader::addLinkOption(const std::string& option) { m_LinkOptions.push_back(option); }
    void HotReloader::removeLinkOption(const std::string& option) { detail::erase(m_LinkOptions, option); }
    void HotReloader::setJobs(unsigned jobs) { m_Jobs = jobs; }
    void HotReloader::setCompiler(const std::string& compiler) { m_Compiler = compiler; }
    void HotReloader::setBuildCommand(const std::string& command, const std::string& library)
    {
        m_BuildCommand = command;
        m_BuildOutput = library;
    }
    void HotReloader::addWatchExtension(const std::string& extension) { m_Extensions += extension + " "; }
    void HotReloader::onReload(std::function<void(HotReloader&)> callback) { m_OnReload = std::move(callback); }

    // shortcut: polls every file's time and size; use inotify if scanning costs too much CPU.
    HotReloader::Snapshot HotReloader::scan(const Directories& sources, const std::vector<std::string>& includes,
                                            const std::string& extensions)
    {
        Snapshot files;
        std::vector<std::pair<std::string, int>> pending; // directory, mode
        enum { Recursive = 1, HeadersOnly = 2 };
        for (const auto& source : sources) pending.emplace_back(source.first, source.second ? Recursive : 0);
        for (const auto& include : includes) pending.emplace_back(include, Recursive | HeadersOnly);

        while (!pending.empty())
        {
            const std::pair<std::string, int> current = pending.back();
            pending.pop_back();
            for (const detail::Entry& entry : detail::list(current.first))
            {
                if (entry.directory)
                {
                    // Build trees hold generated sources, which would retrigger the build.
                    if ((current.second & Recursive) && access((entry.path + "/CMakeCache.txt").c_str(), F_OK) != 0 &&
                        access((entry.path + "/CACHEDIR.TAG").c_str(), F_OK) != 0)
                        pending.emplace_back(entry.path, current.second);
                }
                else if (detail::isHeader(entry.path) || (!(current.second & HeadersOnly) &&
                          (detail::isSource(entry.path) || detail::hasExtension(entry.path, extensions.c_str()))))
                    files[entry.path] = {entry.time, entry.size};
            }
        }
        return files;
    }

    std::future<HotReloader::Result> HotReloader::compile(const Snapshot& files, bool patch)
    {
        m_Built = files;
        if (!m_BuildCommand.empty())
        {
            const std::string base = m_BuildDirectory + "/module" + std::to_string(++m_Builds);
            const std::string command = m_BuildCommand, output = m_BuildOutput;
            return std::async(std::launch::async, [base, command, output]() -> Result {
                const std::string library = base + ".so", log = base + ".log";
                if (!detail::execute({"/bin/sh", "-c", command}, log))
                    return {false, library, detail::readFile(log), 0, false, false};
                // A copy under a new name: the loader would hand back the old library for the same file.
                std::ifstream from(output, std::ios::binary);
                if (!from || !(std::ofstream(library, std::ios::binary) << from.rdbuf()))
                    return {false, library, "the build command did not produce " + output, 0, false, false};
                return {true, library, "", 0, false, false};
            });
        }
        Job job;
        std::istringstream words(m_Compiler);
        for (std::string word; words >> word;) job.compiler.push_back(word);
        if (job.compiler.empty()) job.compiler.push_back(HRCPP_COMPILER);

        std::ostringstream flags;
        flags << detail::standardFlag() << "\n-g -fPIC\n";
#ifndef __clang__
        // Without this GCC pins the library in memory and keeps the old inline statics.
        if (m_Compiler.find("clang") == std::string::npos) flags << "-fno-gnu-unique\n";
#endif
        flags << detail::quote("-DHR_EXPORT=extern \"C\" __attribute__((visibility(\"default\")))") << '\n';
        for (const std::string& directory : m_IncludeDirectories) flags << "-I" << detail::quote(directory) << '\n';
        for (const std::string& option : m_CompileOptions) flags << option << '\n';
        // Last, to win over the options: room for a jump, and no calls that bypass it.
        if (m_Patching) flags << "-fpatchable-function-entry=16\n-fno-inline\n-fsemantic-interposition\n";
        job.patchable = m_Patching;
        job.patch = patch && m_Patching && m_Patchable;
        job.flags = flags.str();

        std::ostringstream linkOptions;
        for (const std::string& option : m_LinkOptions) linkOptions << option << '\n';
        job.linkOptions = linkOptions.str();

        job.files = files;

        job.directory = m_BuildDirectory;
        job.name = "module" + std::to_string(++m_Builds);
        job.jobs = m_Jobs ? m_Jobs : std::max(1u, std::thread::hardware_concurrency());

        Cache* cache = &m_Cache;
        return std::async(std::launch::async, [job, cache]() { return run(job, *cache); });
    }

    HotReloader::Result HotReloader::run(const Job& job, Cache& cache)
    {
        const std::string base = job.directory + "/" + job.name;
        const std::string library = base + ".so";
        std::vector<std::string> sources;
        for (const auto& file : job.files)
            if (detail::isSource(file.first)) sources.push_back(file.first);
        if (sources.empty()) return {false, library, "no source files found", 0, job.patch, job.patchable};

        const std::string flags = job.compiler.back() + '\n' + job.flags;
        if (cache.flags != flags) cache.objects.clear();
        cache.flags = flags;

        std::map<std::string, Object> objects; // drops the objects of deleted sources
        std::vector<std::pair<std::string, Object*>> stale;
        for (const std::string& source : sources)
        {
            Object& object = objects[source] = cache.objects[source];
            if (object.path.empty()) object.path = job.directory + "/object" + std::to_string(++cache.created) + ".o";
            bool changed = object.dependencies.empty();
            for (const auto& dependency : object.dependencies)
            {
                Stamp now;
                changed = changed || !detail::stampOf(dependency.first, now) || now != dependency.second;
            }
            if (changed) stale.emplace_back(source, &object);
        }

        std::vector<std::string> errors(stale.size());
        std::atomic<std::size_t> next(0);
        auto work = [&]() {
            for (std::size_t i; (i = next++) < stale.size();)
            {
                Object& object = *stale[i].second;
                const std::string response = object.path + ".rsp";
                const std::string log = object.path + ".log";
                const std::string rule = object.path + ".d";
                std::ofstream(response) << job.flags << "-c\n-MD\n-MF " << detail::quote(rule) << "\n-o "
                                        << detail::quote(object.path) << '\n' << detail::quote(stale[i].first) << '\n';
                Stamp start; // the file system's own clock
                const bool started = detail::stampOf(response, start);
                object.dependencies.clear();
                object.loaded = false;
                if (!detail::invoke(job.compiler, response, log))
                {
                    errors[i] = detail::readFile(log);
                    continue;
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
                    Stamp stamp;
                    // Unwatched and edited while compiling: forget everything, so it is compiled again.
                    if (!started || !detail::stampOf(path, stamp) || stamp.first >= start.first)
                    {
                        object.dependencies.clear();
                        break;
                    }
                    object.dependencies[path] = stamp;
                }
            }
        };
        std::vector<std::thread> threads;
        for (std::size_t i = 1; i < std::min<std::size_t>(job.jobs, stale.size()); ++i) threads.emplace_back(work);
        work();
        for (std::thread& thread : threads) thread.join();
        cache.objects.swap(objects);

        const int compiled = static_cast<int>(stale.size());
        std::string failures;
        for (const std::string& error : errors) failures += error;
        if (!failures.empty()) return {false, library, failures, compiled, job.patch, job.patchable};

        const std::string response = base + ".rsp";
        const std::string log = base + ".log";
        {
            std::ofstream arguments(response);
            arguments << job.flags << "-shared\n-o " << detail::quote(library) << '\n';
            // A patch holds what is not running yet; the module binds its own calls to itself.
            std::size_t linked = 0;
            for (const std::string& source : sources)
            {
                if (job.patch && cache.objects[source].loaded) continue;
                arguments << detail::quote(cache.objects[source].path) << '\n';
                ++linked;
            }
            if (job.patch)
            {
                if (!linked) return {true, "", "", compiled, true, true};
                // A patch's constructors run on the module's globals; do not destroy those twice.
                const std::string atexit = job.directory + "/atexit.cpp";
                std::ofstream(atexit) << "extern \"C\" __attribute__((visibility(\"hidden\"))) int "
                                         "__wrap___cxa_atexit(void (*)(void*), void*, void*) { return 0; }\n";
                arguments << detail::quote(atexit) << "\n-Wl,--wrap=__cxa_atexit\n";
            }
            else if (job.patchable) arguments << "-Wl,-Bsymbolic\n";
            arguments << job.linkOptions;
        }
        const bool ok = detail::invoke(job.compiler, response, log);
        return {ok, library, detail::readFile(log), compiled, job.patch, job.patchable};
    }

    bool HotReloader::fail(const std::string& message)
    {
        m_Error = message;
        std::fprintf(stderr, "[hrcpp] %s\n", m_Error.c_str());
        return false;
    }

    bool HotReloader::applyPatch(const std::string& library)
    {
#ifdef __x86_64__
        const std::vector<detail::Symbol> symbols = detail::readSymbols(library);
        if (symbols.empty()) return fail("cannot patch: no symbol table (is the module being stripped?)");

        // Loading a patch re-runs constructors on the globals it shares with the module.
        std::vector<std::pair<std::uintptr_t, std::string>> saved;
        for (const detail::Symbol& symbol : symbols)
        {
            if (symbol.function) continue;
            const auto current = m_Data.find(symbol.key);
            if (current == m_Data.end()) continue;
            if (current->second.second != symbol.size)
                return fail("cannot patch: " + symbol.key + " changed size; call build() to restart the module");
            if (symbol.writable)
                saved.emplace_back(current->second.first,
                    std::string(reinterpret_cast<const char*>(current->second.first), current->second.second));
        }

        void* handle = dlopen(library.c_str(), RTLD_NOW | RTLD_GLOBAL);
        if (!handle) return fail(dlerror());
        for (const auto& value : saved)
            std::memcpy(reinterpret_cast<void*>(value.first), value.second.data(), value.second.size());
        m_Patches.emplace_back(handle, library);

        // The symbol table only has file names, so statics of same-named files are ambiguous.
        std::map<std::string, int> names;
        for (const auto& file : m_Built)
            if (detail::isSource(file.first)) ++names[file.first.substr(file.first.rfind('/') + 1)];

        const std::uintptr_t base = detail::loadAddress(handle);
        bool ok = true;
        for (const detail::Symbol& symbol : symbols)
        {
            const std::uintptr_t address = base + symbol.value;
            if (!symbol.function)
            {
                m_Data.insert({symbol.key, {address, symbol.size}}); // keeps the first, which is in use
                continue;
            }
            const std::size_t separator = symbol.key.find('\n');
            if (separator != std::string::npos && names[symbol.key.substr(0, separator)] > 1) continue;
            for (const auto& copy : m_Functions[symbol.key])
                ok = detail::redirect(copy.first, copy.second, address, m_Overwritten) && ok;
            m_Functions[symbol.key].emplace_back(address, symbol.size);
        }
        return ok || fail("cannot patch: the system does not allow writable code");
#else
        (void)library;
        return fail("patching needs x86-64");
#endif
    }

    bool HotReloader::load(const Result& result)
    {
        m_Compiled = result.compiled;
        if (!result.ok) return fail("compile failed:\n" + result.log);
        if (result.patch)
        {
            if (result.library.empty()) // e.g. a file was deleted: nothing to redirect
            {
                m_Error.clear();
                return false;
            }
            if (!applyPatch(result.library)) return false;
        }
        else
        {
            void* library = dlopen(result.library.c_str(), RTLD_NOW | (result.patchable ? RTLD_GLOBAL : RTLD_LOCAL));
            if (!library) return fail(dlerror());

            void* previous = m_Library;
            const std::string previousPath = m_LibraryPath;
            std::vector<std::pair<void*, std::string>> previousPatches;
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
                    if (symbol.function) m_Functions[symbol.key].emplace_back(base + symbol.value, symbol.size);
                    else m_Data.insert({symbol.key, {base + symbol.value, symbol.size}});
            }
#endif
            ++m_Version;
            m_Error.clear();
            if (m_OnReload) m_OnReload(*this);
#ifdef __x86_64__
            detail::restore(previousOverwritten);
#endif
            if (previous)
            {
                dlclose(previous);
                std::remove(previousPath.c_str());
            }
            for (std::size_t i = previousPatches.size(); i-- > 0;)
            {
                dlclose(previousPatches[i].first);
                std::remove(previousPatches[i].second.c_str());
            }
        }
        for (auto& object : m_Cache.objects) object.second.loaded = true;
        if (result.patch)
        {
            ++m_Version;
            m_Error.clear();
            if (m_OnReload) m_OnReload(*this);
        }
        return true;
    }

    bool HotReloader::build()
    {
        if (m_Scan.valid()) m_Scan.get();
        if (m_Pending.valid()) m_Pending.get(); // outdated, rebuild from what is on disk now
        m_Seen = scan(m_SourceDirectories, m_IncludeDirectories, m_Extensions);
        return load(compile(m_Seen, false).get());
    }

    bool HotReloader::update()
    {
        if (m_Pending.valid())
        {
            if (m_Pending.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
            return load(m_Pending.get());
        }

        const auto now = std::chrono::steady_clock::now();
        if (!m_Scan.valid())
        {
            if (now >= m_NextScan) // scanned off this thread: big trees must not stall a frame
            {
                const Directories sources = m_SourceDirectories;
                const std::vector<std::string> includes = m_IncludeDirectories;
                const std::string extensions = m_Extensions;
                m_Scan = std::async(std::launch::async,
                    [sources, includes, extensions]() { return scan(sources, includes, extensions); });
            }
            return false;
        }
        if (m_Scan.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;

        Snapshot files = m_Scan.get();
        m_NextScan = now + std::chrono::milliseconds(100);
        // Build only once two scans agree, so a half-saved file is not compiled.
        const bool stable = files == m_Seen;
        m_Seen = std::move(files);
        if (stable && m_Seen != m_Built) m_Pending = compile(m_Seen, true);
        return false;
    }

    void* HotReloader::symbol(const char* name) const
    {
        void* found = m_Library ? dlsym(m_Library, name) : nullptr;
        for (std::size_t i = m_Patches.size(); !found && i-- > 0;) // names added by a patch
            found = dlsym(m_Patches[i].first, name);
        return found;
    }
}
#endif // HRCPP_IMPLEMENTATION

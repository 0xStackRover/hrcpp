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

        // Written verbatim into the compiler's response file; quote paths with spaces.
        // Comes after the defaults, so e.g. "-std=c++23" or "-O2" overrides them.
        void addCompileOption(const std::string& option);
        void removeCompileOption(const std::string& option);
        // Defaults to the kind of compiler that built your program, found on PATH.
        void setCompiler(const std::string& compiler);

        // Runs after new code is loaded and before the old code is unloaded.
        void onReload(std::function<void(HotReloader&)> callback);

        // Compiles and loads now. Blocks. On failure the previous code stays loaded.
        bool build();
        // Call every frame. Compiles in the background; returns true when new code was swapped in.
        bool update();

        // nullptr if nothing is loaded or the name is missing. Look up again after every reload.
        void* symbol(const char* name) const;
        template <typename Signature>
        Signature* function(const char* name) const
        {
            return reinterpret_cast<Signature*>(symbol(name));
        }

        int version() const { return m_Version; }            // successful loads so far
        const std::string& error() const { return m_Error; } // empty after a successful load

    private:
        struct Result
        {
            bool ok;
            std::string library;
            std::string log;
        };
        // path -> modification time, size
        using Snapshot = std::map<std::string, std::pair<std::uint64_t, std::uint64_t>>;

        Snapshot scan() const;
        std::future<Result> compile(const Snapshot& files);
        bool load(const Result& result);

        std::vector<std::pair<std::string, bool>> m_SourceDirectories;
        std::vector<std::string> m_IncludeDirectories;
        std::vector<std::string> m_CompileOptions;
        std::string m_Compiler;
        std::function<void(HotReloader&)> m_OnReload;

        std::string m_BuildDirectory;
        std::string m_LibraryPath;
        void* m_Library = nullptr;
        int m_Builds = 0;
        int m_Version = 0;
        std::string m_Error;

        Snapshot m_Built;
        Snapshot m_Seen;
        std::chrono::steady_clock::time_point m_NextScan;
        std::future<Result> m_Pending;
    };
}
#endif // HRCPP_H

#if defined(HRCPP_IMPLEMENTATION) && !defined(HRCPP_IMPLEMENTATION_DONE)
#define HRCPP_IMPLEMENTATION_DONE

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <stdexcept>

#include <dirent.h>
#include <dlfcn.h>
#include <sys/stat.h>
#include <unistd.h>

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
                    std::uint64_t(info.st_mtim.tv_sec) * 1000000000u + std::uint64_t(info.st_mtim.tv_nsec),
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
        if (m_Pending.valid()) m_Pending.wait();
        if (m_Library) dlclose(m_Library);
        detail::removeTree(m_BuildDirectory);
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
    void HotReloader::setCompiler(const std::string& compiler) { m_Compiler = compiler; }
    void HotReloader::onReload(std::function<void(HotReloader&)> callback) { m_OnReload = std::move(callback); }

    // shortcut: polls every file's time and size; use OS file events if a tree has many thousands of files.
    HotReloader::Snapshot HotReloader::scan() const
    {
        Snapshot files;
        std::vector<std::pair<std::string, int>> pending; // directory, mode
        enum { Recursive = 1, HeadersOnly = 2 };
        for (const auto& source : m_SourceDirectories) pending.emplace_back(source.first, source.second ? Recursive : 0);
        for (const auto& include : m_IncludeDirectories) pending.emplace_back(include, Recursive | HeadersOnly);

        while (!pending.empty())
        {
            const std::pair<std::string, int> current = pending.back();
            pending.pop_back();
            for (const detail::Entry& entry : detail::list(current.first))
            {
                if (entry.directory)
                {
                    if (current.second & Recursive) pending.emplace_back(entry.path, current.second);
                }
                else if (detail::isHeader(entry.path) || (!(current.second & HeadersOnly) && detail::isSource(entry.path)))
                    files[entry.path] = {entry.time, entry.size};
            }
        }
        return files;
    }

    // shortcut: rebuilds every source in one command; add object caching when a module takes too long.
    std::future<HotReloader::Result> HotReloader::compile(const Snapshot& files)
    {
        m_Built = files;
        const std::string base = m_BuildDirectory + "/module" + std::to_string(++m_Builds);
        const std::string library = base + ".so";
        const std::string response = base + ".rsp";
        const std::string log = base + ".log";

        std::ostringstream arguments;
        arguments << detail::standardFlag() << "\n-g -shared -fPIC\n";
#ifndef __clang__
        // Without this GCC pins the library in memory and keeps the old inline statics.
        if (m_Compiler.find("clang") == std::string::npos) arguments << "-fno-gnu-unique\n";
#endif
        arguments << detail::quote("-DHR_EXPORT=extern \"C\" __attribute__((visibility(\"default\")))") << '\n';
        arguments << "-o " << detail::quote(library) << '\n';
        for (const std::string& directory : m_IncludeDirectories)
            arguments << "-I" << detail::quote(directory) << '\n';

        bool anySource = false;
        for (const auto& file : files)
        {
            if (!detail::isSource(file.first)) continue;
            arguments << detail::quote(file.first) << '\n';
            anySource = true;
        }
        for (const std::string& option : m_CompileOptions) arguments << option << '\n'; // last: link order

        std::ofstream(response) << arguments.str();

        std::string compiler = "'";
        for (char c : m_Compiler) compiler += c == '\'' ? std::string("'\\''") : std::string(1, c);
        const std::string command = compiler + "' @'" + response + "' > '" + log + "' 2>&1";

        return std::async(std::launch::async, [command, library, log, anySource]() -> Result {
            if (!anySource) return {false, library, "no source files found"};
            const bool ok = std::system(command.c_str()) == 0;
            std::ostringstream output;
            output << std::ifstream(log).rdbuf();
            return {ok, library, output.str()};
        });
    }

    bool HotReloader::load(const Result& result)
    {
        void* library = result.ok ? dlopen(result.library.c_str(), RTLD_NOW | RTLD_LOCAL) : nullptr;
        if (!library)
        {
            const char* reason = result.ok ? dlerror() : nullptr;
            m_Error = reason ? reason : "compile failed:\n" + result.log;
            std::fprintf(stderr, "[hrcpp] %s\n", m_Error.c_str());
            return false;
        }

        void* previous = m_Library;
        const std::string previousPath = m_LibraryPath;
        m_Library = library;
        m_LibraryPath = result.library;
        ++m_Version;
        m_Error.clear();
        if (m_OnReload) m_OnReload(*this);
        if (previous)
        {
            dlclose(previous);
            std::remove(previousPath.c_str());
        }
        return true;
    }

    bool HotReloader::build()
    {
        if (m_Pending.valid()) m_Pending.get(); // outdated, rebuild from what is on disk now
        m_Seen = scan();
        return load(compile(m_Seen).get());
    }

    bool HotReloader::update()
    {
        if (m_Pending.valid())
        {
            if (m_Pending.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
            return load(m_Pending.get());
        }

        const auto now = std::chrono::steady_clock::now();
        if (now < m_NextScan) return false;
        m_NextScan = now + std::chrono::milliseconds(100);

        Snapshot files = scan();
        // Build only once two scans agree, so a half-saved file is not compiled.
        const bool stable = files == m_Seen;
        m_Seen = std::move(files);
        if (stable && m_Seen != m_Built) m_Pending = compile(m_Seen);
        return false;
    }

    void* HotReloader::symbol(const char* name) const
    {
        return m_Library ? dlsym(m_Library, name) : nullptr;
    }
}
#endif // HRCPP_IMPLEMENTATION

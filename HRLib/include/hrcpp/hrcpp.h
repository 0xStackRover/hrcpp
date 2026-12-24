#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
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

        void addSourceDirectory(const std::filesystem::path& directory, bool recursive = true);
        void removeSourceDirectory(const std::filesystem::path& directory);
        void addIncludeDirectory(const std::filesystem::path& directory);
        void removeIncludeDirectory(const std::filesystem::path& directory);

        // Written verbatim into the compiler's response file; quote paths with spaces.
        void addCompileOption(const std::string& option);
        void removeCompileOption(const std::string& option);
        // Defaults to the compiler that built this library. Must take the same flags.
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

        int version() const { return m_Version; }                  // successful loads so far
        const std::string& error() const { return m_Error; }       // empty after a successful load

    private:
        struct Result
        {
            bool ok;
            std::filesystem::path library;
            std::string log;
        };
        using Snapshot = std::map<std::filesystem::path, std::pair<std::filesystem::file_time_type, std::uintmax_t>>;

        Snapshot scan() const;
        std::future<Result> compile(const Snapshot& files);
        bool load(const Result& result);
        bool fail(const std::string& message);

        std::vector<std::pair<std::filesystem::path, bool>> m_SourceDirectories;
        std::vector<std::filesystem::path> m_IncludeDirectories;
        std::vector<std::string> m_CompileOptions;
        std::string m_Compiler;
        std::function<void(HotReloader&)> m_OnReload;

        std::filesystem::path m_BuildDirectory;
        std::filesystem::path m_LibraryPath;
        void* m_Library = nullptr;
        int m_Builds = 0;
        int m_Version = 0;
        std::string m_Error;

        Snapshot m_Built;
        Snapshot m_Seen;
        std::chrono::steady_clock::time_point m_NextScan{};
        std::future<Result> m_Pending;
    };
}

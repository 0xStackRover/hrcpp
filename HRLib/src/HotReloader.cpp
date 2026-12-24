#include "hrcpp/hrcpp.h"

#include <cstdio>
#include <cstdlib>
#include <cctype>
#include <fstream>
#include <set>
#include <sstream>
#include <stdexcept>

#ifdef _WIN32
    #define NOMINMAX
    #include <Windows.h>
#else
    #include <dlfcn.h>
#endif

namespace fs = std::filesystem;

namespace hrcpp
{
    namespace
    {
#ifdef _WIN32
        constexpr const char* LIBRARY_EXTENSION = ".dll";

        void* openLibrary(const fs::path& path) { return LoadLibraryW(path.c_str()); }
        void closeLibrary(void* library) { FreeLibrary(static_cast<HMODULE>(library)); }
        std::string loadError() { return "LoadLibrary failed, error " + std::to_string(GetLastError()); }
#else
        constexpr const char* LIBRARY_EXTENSION = ".so";

        void* openLibrary(const fs::path& path) { return dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL); }
        void closeLibrary(void* library) { dlclose(library); }
        std::string loadError()
        {
            const char* message = dlerror();
            return message ? message : "dlopen failed";
        }
#endif

        fs::path makeBuildDirectory()
        {
#ifdef _WIN32
            // %TEMP% is per user. The process id and counter keep instances apart.
            static int counter = 0;
            fs::path directory = fs::temp_directory_path() /
                ("hrcpp-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(counter++));
            fs::create_directories(directory);
            return directory;
#else
            // mkdtemp: private to this user, so nobody can plant a library we would load.
            std::string name = (fs::temp_directory_path() / "hrcpp-XXXXXX").string();
            if (!mkdtemp(name.data()))
                throw std::runtime_error("hrcpp: cannot create build directory " + name);
            return name;
#endif
        }

        std::string quote(const std::string& text)
        {
            std::string quoted = "\"";
            for (char c : text)
            {
#ifndef _MSC_VER
                if (c == '"' || c == '\\') quoted += '\\'; // GCC and Clang unescape response files
#endif
                quoted += c;
            }
            return quoted + '"';
        }

        bool hasExtension(const fs::path& path, std::initializer_list<const char*> extensions)
        {
            for (const char* extension : extensions)
                if (path.extension() == extension) return true;
            return false;
        }

        bool isSource(const fs::path& path) { return hasExtension(path, {".cpp", ".cc", ".cxx"}); }
        bool isHeader(const fs::path& path) { return hasExtension(path, {".h", ".hpp", ".hh", ".hxx", ".inl", ".ipp"}); }

        template <typename T>
        void erase(std::vector<T>& values, const T& value)
        {
            for (auto it = values.begin(); it != values.end();)
                it = *it == value ? values.erase(it) : it + 1;
        }
    }

    HotReloader::HotReloader() : m_Compiler(HRCPP_CXX), m_BuildDirectory(makeBuildDirectory()) {}

    HotReloader::~HotReloader()
    {
        if (m_Pending.valid()) m_Pending.wait();
        if (m_Library) closeLibrary(m_Library);
        std::error_code ignored;
        fs::remove_all(m_BuildDirectory, ignored);
    }

    void HotReloader::addSourceDirectory(const fs::path& directory, bool recursive)
    {
        m_SourceDirectories.emplace_back(directory, recursive);
    }

    void HotReloader::removeSourceDirectory(const fs::path& directory)
    {
        for (auto it = m_SourceDirectories.begin(); it != m_SourceDirectories.end();)
            it = it->first == directory ? m_SourceDirectories.erase(it) : it + 1;
    }

    void HotReloader::addIncludeDirectory(const fs::path& directory) { m_IncludeDirectories.push_back(directory); }
    void HotReloader::removeIncludeDirectory(const fs::path& directory) { erase(m_IncludeDirectories, directory); }
    void HotReloader::addCompileOption(const std::string& option) { m_CompileOptions.push_back(option); }
    void HotReloader::removeCompileOption(const std::string& option) { erase(m_CompileOptions, option); }
    void HotReloader::setCompiler(const std::string& compiler) { m_Compiler = compiler; }
    void HotReloader::onReload(std::function<void(HotReloader&)> callback) { m_OnReload = std::move(callback); }

    // shortcut: polls every file's time and size; use OS file events if a tree has many thousands of files.
    HotReloader::Snapshot HotReloader::scan() const
    {
        Snapshot files;
        auto add = [&files](const fs::directory_entry& entry, bool headersOnly) {
            std::error_code timeError, sizeError;
            if (!isHeader(entry.path()) && (headersOnly || !isSource(entry.path()))) return;
            auto time = entry.last_write_time(timeError);
            auto size = entry.file_size(sizeError);
            if (!timeError && !sizeError) files[entry.path()] = {time, size}; // else: vanished mid-scan
        };
        auto walk = [&add](const fs::path& directory, bool recursive, bool headersOnly) {
            std::error_code error;
            fs::recursive_directory_iterator it(directory, fs::directory_options::skip_permission_denied, error), end;
            while (!error && it != end)
            {
                if (!recursive) it.disable_recursion_pending();
                add(*it, headersOnly);
                it.increment(error);
            }
        };
        for (const auto& [directory, recursive] : m_SourceDirectories) walk(directory, recursive, false);
        for (const auto& directory : m_IncludeDirectories) walk(directory, true, true);
        return files;
    }

    // shortcut: rebuilds every source in one command; add object caching when a module takes too long.
    std::future<HotReloader::Result> HotReloader::compile(const Snapshot& files)
    {
        m_Built = files;
        const std::string name = "module" + std::to_string(++m_Builds);
        const fs::path library = m_BuildDirectory / (name + LIBRARY_EXTENSION);
        const fs::path response = m_BuildDirectory / (name + ".rsp");
        const fs::path log = m_BuildDirectory / (name + ".log");

        std::ostringstream arguments;
#ifdef _MSC_VER
        arguments << "/nologo /std:c++17 /EHsc /Z7 /FC /LD\n";
    #ifdef _DEBUG
        arguments << "/MDd\n"; // the runtime library must match the host's
    #else
        arguments << "/MD\n";
    #endif
        arguments << "/Fo" << quote(m_BuildDirectory.generic_string() + "/") << '\n';
        arguments << "/Fe" << quote(library.generic_string()) << '\n';
        const char* includeFlag = "/I";
#else
        arguments << "-std=c++17 -g -shared -fPIC\n";
    #ifndef __clang__
        // Without this GCC pins the library in memory and keeps the old inline statics.
        if (m_Compiler.find("clang") == std::string::npos) arguments << "-fno-gnu-unique\n";
    #endif
        arguments << "-o " << quote(library.generic_string()) << '\n';
        const char* includeFlag = "-I";
#endif
        arguments << includeFlag << quote(HRCPP_INCLUDE_DIR) << '\n';
        for (const auto& directory : m_IncludeDirectories)
            arguments << includeFlag << quote(directory.generic_string()) << '\n';

        bool anySource = false;
#ifdef _MSC_VER
        std::set<std::string> names;
#endif
        for (const auto& file : files)
        {
            if (!isSource(file.first)) continue;
            fs::path source = file.first;
#ifdef _MSC_VER
            // cl names objects after the file, so a second "x.cpp" would overwrite the first.
            std::string stem = source.stem().string();
            for (char& c : stem) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (!names.insert(stem).second)
            {
                const fs::path wrapper = m_BuildDirectory / (stem + "_" + std::to_string(names.size()) + "_dup.cpp");
                std::ofstream(wrapper) << "#include \"" << fs::absolute(source).generic_string() << "\"\n";
                names.insert(wrapper.stem().string());
                source = wrapper;
            }
#endif
            arguments << quote(source.generic_string()) << '\n';
            anySource = true;
        }
        for (const auto& option : m_CompileOptions) arguments << option << '\n'; // last: link order

        std::ofstream(response) << arguments.str();

#ifdef _WIN32
        std::string command = "\"" + m_Compiler + "\" @\"" + response.string() + "\" > \"" + log.string() + "\" 2>&1";
    #ifdef _MSC_VER
        if (!std::getenv("INCLUDE")) // not started from a developer prompt
            command = "call \"" HRCPP_VCVARS "\" >nul && " + command;
    #endif
        command = "\"" + command + "\""; // cmd.exe strips one outer pair of quotes
#else
        std::string compiler = "'";
        for (char c : m_Compiler) compiler += c == '\'' ? std::string("'\\''") : std::string(1, c);
        std::string command = compiler + "' @'" + response.string() + "' > '" + log.string() + "' 2>&1";
#endif

        return std::async(std::launch::async, [command, library, log, anySource]() -> Result {
            if (!anySource) return {false, library, "no source files found"};
            const bool ok = std::system(command.c_str()) == 0;
            std::ostringstream output;
            output << std::ifstream(log).rdbuf();
            return {ok, library, output.str()};
        });
    }

    bool HotReloader::fail(const std::string& message)
    {
        m_Error = message;
        std::fprintf(stderr, "[hrcpp] %s\n", message.c_str());
        return false;
    }

    bool HotReloader::load(const Result& result)
    {
        if (!result.ok) return fail("compile failed:\n" + result.log);

        void* library = openLibrary(result.library);
        if (!library) return fail(loadError());

        void* previous = std::exchange(m_Library, library);
        const fs::path previousPath = std::exchange(m_LibraryPath, result.library);
        ++m_Version;
        m_Error.clear();
        if (m_OnReload) m_OnReload(*this);
        if (previous)
        {
            closeLibrary(previous);
            std::error_code ignored;
            fs::remove(previousPath, ignored);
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
        if (!m_Library) return nullptr;
#ifdef _WIN32
        return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(m_Library), name));
#else
        return dlsym(m_Library, name);
#endif
    }
}

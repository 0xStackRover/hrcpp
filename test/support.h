// Shared by the tests. Plain checks, no framework: hrcpp has no dependencies.
#pragma once
#define HRCPP_IMPLEMENTATION
#include "hrcpp.h"

#include <cstdio>
#include <cstdlib>
#include <thread>

#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #condition);                                         \
            std::exit(1);                                                                                              \
        }                                                                                                              \
    } while (0)

namespace test
{
    // An empty directory, removed when the test passes; a failed one is left for inspection.
    class Directory
    {
      public:
        explicit Directory(const std::string& name) : m_Path(name)
        {
            hrcpp::detail::removeTree(m_Path);
            CHECK(mkdir(m_Path.c_str(), 0700) == 0);
        }
        ~Directory() { hrcpp::detail::removeTree(m_Path); }
        Directory(const Directory&) = delete;
        Directory& operator=(const Directory&) = delete;

        std::string path(const std::string& name = "") const { return name.empty() ? m_Path : m_Path + "/" + name; }
        void write(const std::string& name, const std::string& text) const { std::ofstream(path(name)) << text; }
        void remove(const std::string& name) const { std::remove(path(name).c_str()); }
        void makeDirectory(const std::string& name) const { CHECK(mkdir(path(name).c_str(), 0700) == 0); }

      private:
        std::string m_Path;
    };

    // True once new code is loaded; false when a build fails or nothing happens.
    inline bool waitForReload(hrcpp::HotReloader& reloader, int seconds = 60)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
        const std::string previousError = reloader.error();
        while (std::chrono::steady_clock::now() < deadline)
        {
            if (reloader.update()) return true;
            if (reloader.error() != previousError && !reloader.error().empty()) return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return false;
    }
} // namespace test

// Reloads many times over: memory maps, open files and temporary files must not pile up.
// usage: soak_test [reloads]
#include "support.h"

static int count(const std::string& directory)
{
    return static_cast<int>(hrcpp::detail::list(directory).size());
}

static int mappedModules()
{
    std::ifstream maps("/proc/self/maps");
    int modules = 0;
    for (std::string line; std::getline(maps, line);)
        modules += line.find("/hrcpp-") != std::string::npos && line.find("r-xp") != std::string::npos;
    return modules;
}

int main(int argc, char** argv)
{
    const int reloads = argc > 1 ? std::atoi(argv[1]) : 100;
    const test::Directory dir("hrcpp soak dir");
    dir.makeDirectory("src");
    dir.makeDirectory("tmp");
    setenv("TMPDIR", dir.path("tmp").c_str(), 1);

    const auto module = [](int value) {
        // An inline static is what would pin the old library in memory with GCC.
        return "#include <string>\ninline std::string& text() { static std::string s; return s; }\n"
               "int global = " +
               std::to_string(value) +
               ";\n"
               "HR_EXPORT int value() { text() += 'x'; return global; }\n";
    };
    dir.write("src/game.cpp", module(0));
    hrcpp::HotReloader reloader;
    reloader.addSourceDirectory(dir.path("src"));
    CHECK(reloader.build());

    const std::string build = hrcpp::detail::list(dir.path("tmp")).front().path;
    int files = 0, descriptors = 0;
    for (int i = 1; i <= reloads; ++i)
    {
        dir.write("src/game.cpp", module(i));
        CHECK(reloader.build());
        CHECK(reloader.function<int()>("value")() == i);
        CHECK(mappedModules() == 1);
        if (i == 1)
        {
            files = count(build);
            descriptors = count("/proc/self/fd");
        }
    }
    CHECK(reloader.version() == reloads + 1);
    CHECK(count(build) == files);
    CHECK(count("/proc/self/fd") == descriptors);
    std::printf("OK: %d reloads\n", reloads);
}

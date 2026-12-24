#include "hrcpp/hrcpp.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <thread>

namespace fs = std::filesystem;

#define CHECK(x) do { if (!(x)) { std::printf("FAILED line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

static void write(const fs::path& path, const std::string& text) { std::ofstream(path) << text; }

static bool waitForReload(hrcpp::HotReloader& reloader)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    const std::string previousError = reloader.error();
    while (std::chrono::steady_clock::now() < deadline)
    {
        if (reloader.update()) return true;
        if (reloader.error() != previousError && !reloader.error().empty()) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

int main()
{
    // Spaces in the path check the quoting.
    const fs::path root = fs::temp_directory_path() / "hrcpp test dir";
    fs::remove_all(root);
    fs::create_directories(root / "src");
    fs::create_directories(root / "include");
    write(root / "include" / "step.h", "#define STEP 1\n");
    const std::string module =
        "#include <hrcpp/module.h>\n#include \"step.h\"\n"
        "inline int& calls() { static int n = 0; return n; }\n"
        "HR_EXPORT void tick(int* state) { ++calls(); *state += STEP; }\n"
        "HR_EXPORT int moduleCalls() { return calls(); }\n";
    write(root / "src" / "game.cpp", module);

    {
        hrcpp::HotReloader reloader;
        reloader.addSourceDirectory(root / "src");
        reloader.addIncludeDirectory(root / "include");

        int reloads = 0;
        reloader.onReload([&](hrcpp::HotReloader& r) { ++reloads; CHECK(r.symbol("tick")); });

        CHECK(reloader.symbol("tick") == nullptr);
        CHECK(reloader.build());
        int state = 0;
        reloader.function<void(int*)>("tick")(&state);
        CHECK(state == 1 && reloads == 1);

        // A header change triggers a reload; host state survives, module statics reset.
        write(root / "include" / "step.h", "#define STEP 10\n");
        CHECK(waitForReload(reloader));
        CHECK(reloader.function<int()>("moduleCalls")() == 0);
        reloader.function<void(int*)>("tick")(&state);
        CHECK(state == 11 && reloader.version() == 2);

        // Broken code is reported and the old code keeps running.
        write(root / "src" / "game.cpp", "this is not C++\n");
        CHECK(!waitForReload(reloader));
        CHECK(!reloader.error().empty());
        reloader.function<void(int*)>("tick")(&state);
        CHECK(state == 21 && reloader.version() == 2);

        // Fixing it recovers, and a new file is picked up.
        write(root / "src" / "extra.cpp", "#include <hrcpp/module.h>\nHR_EXPORT int extra() { return 7; }\n");
        write(root / "src" / "game.cpp", module);
        CHECK(reloader.build());
        CHECK(reloader.error().empty() && reloader.function<int()>("extra")() == 7);
        CHECK(reloader.symbol("missing") == nullptr);

        // Two sources with one file name must not overwrite each other's object file.
        fs::create_directories(root / "src" / "sub");
        write(root / "src" / "sub" / "extra.cpp", "#include <hrcpp/module.h>\nHR_EXPORT int other() { return 8; }\n");
        CHECK(reloader.build());
        CHECK(reloader.function<int()>("extra")() == 7 && reloader.function<int()>("other")() == 8);
    }

    fs::remove_all(root);
    std::puts("OK");
}

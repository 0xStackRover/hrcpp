#define HRCPP_IMPLEMENTATION
#include "hrcpp.h"

#include <cstdio>
#include <cstdlib>
#include <thread>
#define MAKE_DIRECTORY(path) mkdir(path, 0700)

#define CHECK(x) do { if (!(x)) { std::printf("FAILED line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

static void write(const std::string& path, const std::string& text) { std::ofstream(path) << text; }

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
    const std::string root = "hrcpp test dir";
    hrcpp::detail::removeTree(root);
    MAKE_DIRECTORY(root.c_str());
    MAKE_DIRECTORY((root + "/src").c_str());
    MAKE_DIRECTORY((root + "/include").c_str());
    write(root + "/include/step.h", "#define STEP 1\n");
    const std::string module = // no hrcpp include: HR_EXPORT comes from the command line
        "#include \"step.h\"\n"
        "static int calls = 0;\n"
        "HR_EXPORT void tick(int* state) { ++calls; *state += STEP; }\n"
        "HR_EXPORT int moduleCalls() { return calls; }\n"
        "HR_EXPORT long standard() { return __cplusplus; }\n";
    write(root + "/src/game.cpp", module);

    {
        hrcpp::HotReloader reloader;
        reloader.addSourceDirectory(root + "/src");
        reloader.addIncludeDirectory(root + "/include");
        reloader.addIncludeDirectory(HRCPP_ROOT);

        int reloads = 0;
        reloader.onReload([&](hrcpp::HotReloader& r) { ++reloads; CHECK(r.symbol("tick")); });

        CHECK(reloader.symbol("tick") == nullptr);
        CHECK(reloader.build());
        int state = 0;
        reloader.function<void(int*)>("tick")(&state);
        CHECK(state == 1 && reloads == 1);
        CHECK(reloader.function<long()>("standard")() == static_cast<long>(__cplusplus));

        // A header change triggers a reload; host state survives, module statics reset.
        write(root + "/include/step.h", "#define STEP 10\n");
        CHECK(waitForReload(reloader));
        CHECK(reloader.function<int()>("moduleCalls")() == 0);
        reloader.function<void(int*)>("tick")(&state);
        CHECK(state == 11 && reloader.version() == 2);

        // Broken code is reported and the old code keeps running.
        write(root + "/src/game.cpp", "this is not C++\n");
        CHECK(!waitForReload(reloader));
        CHECK(!reloader.error().empty());
        reloader.function<void(int*)>("tick")(&state);
        CHECK(state == 21 && reloader.version() == 2);

        // Fixing it recovers, and a new file that includes hrcpp.h is picked up.
        write(root + "/src/extra.cpp", "#include \"hrcpp.h\"\nHR_EXPORT int extra() { return 7; }\n");
        write(root + "/src/game.cpp", module);
        CHECK(reloader.build());
        CHECK(reloader.error().empty() && reloader.function<int()>("extra")() == 7);
        CHECK(reloader.symbol("missing") == nullptr);

        // Only what changed is recompiled, however many files the module has.
        for (int i = 0; i < 40; ++i)
            write(root + "/src/part" + std::to_string(i) + ".cpp",
                  "HR_EXPORT int part" + std::to_string(i) + "() { return 1; }\n");
        CHECK(reloader.build() && reloader.compiledFiles() == 40);
        CHECK(reloader.build() && reloader.compiledFiles() == 0);
        write(root + "/src/part7.cpp", "HR_EXPORT int part7() { return 700; }\n");
        CHECK(reloader.build() && reloader.compiledFiles() == 1);
        CHECK(reloader.function<int()>("part7")() == 700);
        write(root + "/include/step.h", "#define STEP 100\n"); // only game.cpp includes it
        CHECK(reloader.build() && reloader.compiledFiles() == 1);
        std::remove((root + "/src/part7.cpp").c_str());
        CHECK(reloader.build() && reloader.symbol("part7") == nullptr);

        // Link options reach the link step.
        reloader.addLinkOption("-lhrcpp_no_such_library");
        CHECK(!reloader.build() && reloader.error().find("hrcpp_no_such_library") != std::string::npos);
        reloader.removeLinkOption("-lhrcpp_no_such_library");
        reloader.setCompiler("hrcpp-no-such-compiler");
        CHECK(!reloader.build() && reloader.error().find("cannot run") != std::string::npos);
    }

    // The project's own build command, here building C: large projects and other languages.
    {
        const std::string source = root + "/src/plugin.c", output = root + "/plugin.so";
        write(source, "int answer(void) { return 1; }\n");
        hrcpp::HotReloader reloader;
        reloader.addSourceDirectory(root + "/src", false);
        reloader.addWatchExtension(".c");
        reloader.setBuildCommand("cc -shared -fPIC '" + source + "' -o '" + output + "'", output);
        CHECK(reloader.build() && reloader.function<int()>("answer")() == 1);
        write(source, "int answer(void) { return 2; }\n");
        CHECK(waitForReload(reloader) && reloader.function<int()>("answer")() == 2);
        write(source, "nonsense\n");
        CHECK(!waitForReload(reloader) && reloader.function<int()>("answer")() == 2);
        reloader.setBuildCommand("true", root + "/missing.so");
        CHECK(!reloader.build() && reloader.error().find("did not produce") != std::string::npos);
    }

    hrcpp::detail::removeTree(root);
    std::puts("OK");
}

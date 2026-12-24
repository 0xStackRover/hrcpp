#include "support.h"

using test::waitForReload;

static void write(const std::string& path, const std::string& text)
{
    std::ofstream(path) << text;
}

int main()
{
    // Spaces in the path check the quoting.
    const std::string root = "hrcpp test dir";
    hrcpp::detail::removeTree(root);
    mkdir(root.c_str(), 0700);
    mkdir((root + "/src").c_str(), 0700);
    mkdir((root + "/include").c_str(), 0700);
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
        reloader.onReload([&](hrcpp::HotReloader& r) {
            ++reloads;
            CHECK(r.symbol("tick"));
        });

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

    // Another compiler than the one that built this program: old inline statics must not survive.
    for (const char* compiler : {"g++", "clang++"})
    {
        if (!hrcpp::detail::execute({compiler, "--version"}, root + "/version")) continue;
        const std::string source = root + "/other/m.cpp";
        const auto code = [](const std::string& value) {
            return "inline int& v() { static int x = " + value + "; return x; }\nHR_EXPORT int get() { return v(); }\n";
        };
        mkdir((root + "/other").c_str(), 0700);
        write(source, code("1"));
        hrcpp::HotReloader reloader;
        reloader.addSourceDirectory(root + "/other");
        reloader.setCompiler(compiler);
        CHECK(reloader.build() && reloader.function<int()>("get")() == 1);
        write(source, code("22"));
        CHECK(reloader.build() && reloader.function<int()>("get")() == 22);
    }

    hrcpp::detail::removeTree(root);
    std::puts("OK");
}

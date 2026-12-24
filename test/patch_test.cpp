#define HRCPP_IMPLEMENTATION
#include "hrcpp.h"

#include <cstdio>
#include <cstdlib>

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

// game.cpp holds state and behaviour; BONUS and EXTRA are what each edit changes.
static std::string game(int bonus, const std::string& extra = "", const std::string& size = "4")
{
    return "#include <string>\n#include <vector>\n#include \"shape.h\"\n"
           "int score = 0;\n"
           "std::vector<std::string> history;\n"
           "std::string title = \"a title long enough to live on the heap, not inline\";\n"
           "int table[" + size + "];\n"
           "static int scale() { return " + std::to_string(bonus) + "; }\n"
           "int Shape::area() const { return scale(); }\n"
           "Shape* makeShape() { static Shape shape; return &shape; }\n"
           "int bonus() { return scale(); }\n"
           "HR_EXPORT void play() { score += bonus(); history.push_back(title); table[0] = score; }\n"
           "HR_EXPORT int total() { return score; }\n"
           "HR_EXPORT int entries() { return (int)history.size(); }\n" + extra;
}

int main(int argc, char** argv)
{
    const std::string root = argc > 1 ? argv[1] : "hrcpp patch dir";
    hrcpp::detail::removeTree(root);
    mkdir(root.c_str(), 0700);
    write(root + "/shape.h", "#pragma once\nstruct Shape { virtual int area() const; };\n"
                             "Shape* makeShape();\nint bonus();\nextern int score;\n");
    write(root + "/game.cpp", game(1));
    // Never edited, so never recompiled: its calls must still reach the new code.
    write(root + "/other.cpp", "#include \"shape.h\"\n"
                               "HR_EXPORT int viaOther() { return bonus(); }\n"
                               "HR_EXPORT int viaVirtual() { return makeShape()->area(); }\n");

    for (const char* optimisation : {"-O0", "-O2"})
    {
        write(root + "/game.cpp", game(1));
        hrcpp::HotReloader reloader;
        CHECK(reloader.setPatching(true));
        reloader.addSourceDirectory(root);
        reloader.addCompileOption(optimisation);
        CHECK(reloader.build());

        auto* play = reloader.function<void()>("play"); // kept across patches on purpose
        auto* total = reloader.function<int()>("total");
        auto* entries = reloader.function<int()>("entries");
        auto* viaOther = reloader.function<int()>("viaOther");
        auto* viaVirtual = reloader.function<int()>("viaVirtual");
        play();
        play();
        CHECK(total() == 2 && entries() == 2 && viaOther() == 1 && viaVirtual() == 1);

        write(root + "/game.cpp", game(10));
        CHECK(waitForReload(reloader) && reloader.compiledFiles() == 1);
        CHECK(total() == 2 && entries() == 2); // globals kept, constructors did not wipe them
        play();
        CHECK(total() == 12 && entries() == 3 && viaOther() == 10 && viaVirtual() == 10);

        // Patch a patch, adding a function.
        write(root + "/game.cpp", game(100, "HR_EXPORT int added() { return score + bonus(); }\n"));
        CHECK(waitForReload(reloader));
        play();
        CHECK(total() == 112 && entries() == 4 && viaOther() == 100 && viaVirtual() == 100);
        CHECK(reloader.function<int()>("added")() == 212);

        // A global that changed size cannot be patched: refused, old code keeps running.
        write(root + "/game.cpp", game(5, "", "64"));
        CHECK(!waitForReload(reloader));
        CHECK(reloader.error().find("table changed size") != std::string::npos);
        CHECK(total() == 112 && viaOther() == 100);

        // Undoing the change patches again.
        write(root + "/game.cpp", game(7));
        CHECK(waitForReload(reloader));
        play();
        CHECK(total() == 119 && viaOther() == 7);

        // Same file name, same static function name, different folders: must not cross over.
        mkdir((root + "/a").c_str(), 0700);
        mkdir((root + "/b").c_str(), 0700);
        const std::string twin = "static int who() { return ";
        write(root + "/a/twin.cpp", twin + "1; }\nHR_EXPORT int first() { return who(); }\n");
        write(root + "/b/twin.cpp", twin + "2; }\nHR_EXPORT int second() { return who(); }\n");
        CHECK(waitForReload(reloader));
        write(root + "/a/twin.cpp", twin + "3; }\nHR_EXPORT int first() { return who(); }\n");
        CHECK(waitForReload(reloader));
        CHECK(reloader.function<int()>("first")() == 3 && reloader.function<int()>("second")() == 2);
        hrcpp::detail::removeTree(root + "/a");
        hrcpp::detail::removeTree(root + "/b");

        // build() reloads the whole module and resets it, old definitions notwithstanding.
        CHECK(reloader.build());
        CHECK(reloader.function<int()>("total")() == 0);
        CHECK(reloader.function<int()>("viaOther")() == 7);
        write(root + "/game.cpp", game(9));
        CHECK(waitForReload(reloader));
        CHECK(reloader.function<int()>("viaOther")() == 9);
    }

    hrcpp::detail::removeTree(root);
    std::puts("OK");
}

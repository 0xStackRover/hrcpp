// The project's own build command, here compiling C: large projects and other languages.
#include "support.h"

using test::waitForReload;

int main()
{
    const test::Directory dir("hrcpp command dir");
    dir.makeDirectory("src");
    const std::string source = dir.path("src/plugin.c"), output = dir.path("plugin.so");
    const std::string compile = "cc -shared -fPIC '" + source + "' -o '" + output + "'";
    dir.write("src/plugin.c", "int answer(void) { return 1; }\n");

    hrcpp::HotReloader reloader;
    reloader.addSourceDirectory(dir.path("src"));
    reloader.addWatchExtension("c"); // the dot is optional
    reloader.setBuildCommand(compile, output);
    CHECK(reloader.build() && reloader.function<int()>("answer")() == 1);

    dir.write("src/plugin.c", "int answer(void) { return 2; }\n");
    CHECK(waitForReload(reloader) && reloader.function<int()>("answer")() == 2);

    // A failed build keeps the old code, and its messages are reported.
    dir.write("src/plugin.c", "nonsense\n");
    CHECK(!waitForReload(reloader) && reloader.function<int()>("answer")() == 2);
    CHECK(reloader.error().find("nonsense") != std::string::npos);

    reloader.setBuildCommand("true", dir.path("missing.so"));
    CHECK(!reloader.build() && reloader.error().find("did not produce") != std::string::npos);

    // Something that is not a library.
    reloader.setBuildCommand("echo text > '" + output + "'", output);
    CHECK(!reloader.build() && !reloader.error().empty());
    CHECK(reloader.function<int()>("answer")() == 2 && reloader.version() == 2);
    std::puts("OK");
}

// The helpers, without compiling anything.
#include "support.h"

#include <algorithm>
#include <signal.h>
#include <sys/time.h>

namespace detail = hrcpp::detail;
using Words = std::vector<std::string>;

static void paths()
{
    CHECK(detail::normalize("a/b///") == "a/b");
    CHECK(detail::normalize("/") == "/");
    CHECK(detail::hasExtension("a.rs", " .rs "));
    CHECK(!detail::hasExtension("a.r", " .rs "));
    CHECK(!detail::hasExtension("dir.rs/file", " .rs "));
    CHECK(!detail::hasExtension("Makefile", " .rs "));
    CHECK(detail::withDot("rs") == ".rs" && detail::withDot(".rs") == ".rs" && detail::withDot("").empty());
    CHECK(detail::isSource("x.cpp") && detail::isSource("x.cc") && detail::isSource("x.cxx"));
    CHECK(!detail::isSource("x.c") && !detail::isSource("x.h"));
    CHECK(detail::isHeader("x.hpp") && detail::isHeader("x.inl") && !detail::isHeader("x.cpp"));
}

static void compilerText()
{
    CHECK(detail::quote("a b") == "\"a b\"");
    CHECK(detail::quote("say \"hi\" \\") == "\"say \\\"hi\\\" \\\\\"");

    CHECK(detail::parseDependencies("out.o: a.cpp b.h\n") == Words({"a.cpp", "b.h"}));
    CHECK(detail::parseDependencies("out.o: a.cpp \\\n b.h \\\n c.h\n") == Words({"a.cpp", "b.h", "c.h"}));
    CHECK(detail::parseDependencies("out.o: my\\ dir/a.cpp a\\#b.h c$$d.h\n") ==
          Words({"my dir/a.cpp", "a#b.h", "c$d.h"}));
    CHECK(detail::parseDependencies("my\\ dir/out.o: a.cpp") == Words({"a.cpp"}));
    CHECK(detail::parseDependencies("").empty());
}

static void files()
{
    const test::Directory dir("hrcpp unit dir");
    dir.write("a.txt", "12345");
    dir.makeDirectory("sub");
    CHECK(symlink("a.txt", dir.path("link").c_str()) == 0);
    CHECK(symlink("sub", dir.path("loop").c_str()) == 0); // links to directories are not followed
    CHECK(symlink("nowhere", dir.path("dangling").c_str()) == 0);

    Words names;
    for (const detail::Entry& entry : detail::list(dir.path()))
        names.push_back(entry.path.substr(entry.path.rfind('/') + 1));
    std::sort(names.begin(), names.end());
    CHECK(names == Words({"a.txt", "link", "sub"}));
    CHECK(detail::list(dir.path("missing")).empty());

    detail::Stamp before = {0, 0}, after = {0, 0};
    CHECK(detail::stampOf(dir.path("a.txt"), before) && before.size == 5);
    dir.write("a.txt", "123456");
    CHECK(detail::stampOf(dir.path("a.txt"), after) && after != before);
    CHECK(!detail::stampOf(dir.path("missing"), after));

    CHECK(!detail::isBuildTree(dir.path("sub")));
    dir.write("sub/CACHEDIR.TAG", "");
    CHECK(detail::isBuildTree(dir.path("sub")));
}

static volatile sig_atomic_t alarms = 0;
static void onAlarm(int)
{
    ++alarms;
}

static void processes()
{
    const test::Directory dir("hrcpp unit dir");
    CHECK(detail::execute({"/bin/sh", "-c", "echo out; echo err >&2"}, dir.path("log")));
    CHECK(detail::readFile(dir.path("log")) == "out\nerr\n");
    CHECK(!detail::execute({"/bin/sh", "-c", "exit 3"}, dir.path("log")));
    CHECK(!detail::execute({"hrcpp-no-such-program"}, dir.path("log")));
    CHECK(detail::readFile(dir.path("log")).find("cannot run") != std::string::npos);

    // A host that uses signals must not see builds fail: waiting is interrupted, then resumed.
    struct sigaction action = {}, previous = {};
    action.sa_handler = onAlarm; // no SA_RESTART
    CHECK(sigaction(SIGALRM, &action, &previous) == 0);
    const itimerval every = {{0, 5000}, {0, 5000}}, off = {{0, 0}, {0, 0}};
    CHECK(setitimer(ITIMER_REAL, &every, nullptr) == 0);
    const bool ran = detail::execute({"/bin/sh", "-c", "sleep 0.3"}, dir.path("log"));
    setitimer(ITIMER_REAL, &off, nullptr);
    sigaction(SIGALRM, &previous, nullptr);
    CHECK(ran && alarms > 0);
}

// Servers often ignore SIGCHLD, or reap every child in a handler.
static void reapAll(int)
{
    const int saved = errno; // a handler must not change what the interrupted code sees
    while (waitpid(-1, nullptr, WNOHANG) > 0)
    {
    }
    errno = saved;
}

static void lostExitStatus()
{
    const test::Directory dir("hrcpp unit dir");
    for (void (*handler)(int) : {SIG_IGN, &reapAll})
    {
        const auto previous = signal(SIGCHLD, handler);
        CHECK(detail::execute({"/bin/sh", "-c", "echo 'a b'"}, dir.path("log")));
        CHECK(detail::readFile(dir.path("log")) == "a b\n");
        CHECK(!detail::execute({"/bin/sh", "-c", "exit 3"}, dir.path("log")));
        CHECK(!detail::execute({"hrcpp-no-such-program"}, dir.path("log")));
        CHECK(detail::execute({"printf", "%s", "$HOME; x"}, dir.path("log")));
        CHECK(detail::readFile(dir.path("log")) == "$HOME; x"); // not interpreted by the shell
        // The compiler waits for its own children, which an inherited SIG_IGN would break.
        dir.write("a.cpp", "int answer() { return 1; }\n");
        CHECK(detail::execute({"c++", "-shared", "-fPIC", "-o", dir.path("a.so"), dir.path("a.cpp")}, dir.path("log")));
        signal(SIGCHLD, previous);
    }
}

static void delays()
{
    using std::chrono::milliseconds;
    CHECK(detail::scanDelay(milliseconds(1), milliseconds(100)) == milliseconds(100));
    CHECK(detail::scanDelay(milliseconds(50), milliseconds(100)) == milliseconds(500));
    CHECK(detail::scanDelay(milliseconds(900), milliseconds(100)) == milliseconds(2000));
}

static void logColors()
{
    CHECK(std::string(detail::colorOf("error: x")) == "\033[31m");
    CHECK(std::string(detail::colorOf("changed a.cpp")) == "\033[33m");
    CHECK(std::string(detail::colorOf("patched 1 object file(s)")) == "\033[32m");
    CHECK(std::string(detail::colorOf("program exited")).empty());
}

static void layouts()
{
    const std::string cu = " <0><b>: Abbrev Number: 1 (DW_TAG_compile_unit)\n"
                           " <1><20>: Abbrev Number: 2 (DW_TAG_base_type)\n"
                           "    <21>   DW_AT_name        : (indirect string, offset: 0x5): int\n"
                           " <1><2d>: Abbrev Number: 3 (DW_TAG_structure_type)\n"
                           "    <2e>   DW_AT_name        : World\n"
                           "    <32>   DW_AT_byte_size   : 4\n"
                           " <2><3a>: Abbrev Number: 4 (DW_TAG_member)\n"
                           "    <3b>   DW_AT_name        : ticks\n"
                           "    <3f>   DW_AT_type        : <0x20>\n"
                           "    <43>   DW_AT_data_member_location: 0\n";
    const auto read = [](const std::string& text) {
        std::istringstream stream(text);
        detail::Layouts types;
        CHECK(detail::parseLayouts(stream, types));
        return types;
    };
    std::string renamed = cu;
    renamed.replace(renamed.find(": ticks"), 7, ": frame");
    CHECK(detail::changedLayout(read(cu), read(cu)).empty());
    CHECK(detail::changedLayout(read(cu), read(renamed)) == "World");
    std::istringstream nothing("no debug information");
    detail::Layouts types;
    CHECK(!detail::parseLayouts(nothing, types));
}

#ifdef __x86_64__
static void roomForJump()
{
    const auto room = [](std::initializer_list<unsigned char> start) {
        unsigned char code[32] = {};
        std::copy(start.begin(), start.end(), code);
        return detail::hasRoomForJump(reinterpret_cast<std::uintptr_t>(code), sizeof code);
    };
    // GCC writes sixteen single no-ops, Clang a few long ones.
    CHECK(room({0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90}));
    CHECK(room({0x66, 0x2e, 0x0f, 0x1f, 0x84, 0, 0, 0, 0, 0, 0x0f, 0x1f, 0x44, 0, 0}));
    CHECK(!room({0x90, 0xc3}));          // one no-op, as in hand-written system code
    CHECK(!room({0x0f, 0x1f, 0, 0x55})); // alignment
}
#endif

static void ownObjects()
{
    const std::vector<detail::Unit> program = {{"/p/main.cpp", "-O1"}, {"/p/a.cpp", "-O1"}};
    const std::vector<std::pair<std::string, detail::Unit>> rebuilt = {{"test/a.o", {"/p/a.cpp", "-O0"}},
                                                                       {"app/a.o", {"/p/a.cpp", "-O1"}},
                                                                       {"new.o", {"/p/new.cpp", "-O1"}},
                                                                       {"a_test.o", {"/p/a_test.cpp", "-O1"}}};
    // new.cpp is in the rebuilt program, a_test.cpp is not
    CHECK((detail::ownObjects(rebuilt, program, {"main.cpp", "a.cpp", "new.cpp"}) ==
           std::vector<std::string>{"app/a.o", "new.o"}));
}

static void garbledDump()
{
    std::istringstream dump(" <0><b>: Abbrev Number: 1 (DW_TAG_compile_unit)\n"
                            " <-19><c>: Abbrev Number: 2 (DW_TAG_structure_type)\n");
    detail::Layouts layouts;
    bool broken = false;
    CHECK(!detail::parseLayouts(dump, layouts, nullptr, &broken));
    CHECK(broken);
}

int main()
{
    garbledDump();
    paths();
    compilerText();
    files();
    processes();
    lostExitStatus();
    delays();
    logColors();
    layouts();
    ownObjects();
#ifdef __x86_64__
    roomForJump();
#endif
    std::puts("OK");
}

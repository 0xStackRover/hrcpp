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

// Compiled by the real compiler, in each version of debug information it can write.
static void layouts()
{
    const test::Directory dir("hrcpp unit dir");
    const std::string first = "#include <string>\n"
                              "namespace game { struct World { int ticks; std::string name; virtual void a() {} }; }\n"
                              "typedef struct { int x; int y[3]; } Point;\n"
                              "game::World world; Point point;\n";
    std::string renamed = first, grown = first, retyped = first;
    retyped.replace(retyped.find("int ticks"), 3, "float"); // the same size: only the type differs
    renamed.replace(renamed.find("ticks"), 5, "frame");
    grown.replace(grown.find("y[3]"), 4, "y[4]");
    const auto read = [&](const std::string& text, const std::string& flags, detail::Unit* unit) {
        dir.write("a.cpp", text);
        CHECK(detail::execute(
            {"/bin/sh", "-c",
             "cd " + detail::quote(dir.path()) + " && ${CXX:-c++} -std=c++11 -g " + flags + " -c a.cpp -o a.o"},
            dir.path("log")));
        detail::Layouts types;
        std::vector<detail::Unit> units;
        bool broken = false;
        CHECK(detail::readLayouts(dir.path("a.o"), types, &units, &broken));
        CHECK(!broken && units.size() == 1);
        if (unit) *unit = units[0];
        return types;
    };
    // Types that cannot be seen must not pass for types that did not change.
    for (const std::string flags : {"-gdwarf-4 -fdebug-types-section", "-g1"})
    {
        read(first, "-gdwarf-4", nullptr);
        CHECK(detail::execute(
            {"/bin/sh", "-c",
             "cd " + detail::quote(dir.path()) + " && ${CXX:-c++} -std=c++11 -g " + flags + " -c a.cpp -o a.o"},
            dir.path("log")));
        detail::Layouts types;
        std::vector<detail::Unit> units;
        bool broken = false;
        const bool seen = detail::readLayouts(dir.path("a.o"), types, &units, &broken);
        // Clang's producer does not say -g1; its line tables have no types and no unit of them.
        CHECK(!seen || broken || !types.empty());
    }
    // A value added before others changes what stored ones mean.
    CHECK(!detail::changedLayout(read("enum class State { Idle, Run }; State state;\n", "-gdwarf-4", nullptr),
                                 read("enum class State { Idle, Walk, Run }; State state;\n", "-gdwarf-4", nullptr))
               .empty());
    for (const std::string flags : {"-gdwarf-4", "-gdwarf-5"})
    {
        detail::Unit unit;
        const detail::Layouts before = read(first, flags, &unit);
        CHECK(before.count("game::World") && before.count("Point"));
        CHECK(unit.source.find("/a.cpp") != std::string::npos);
        CHECK(!unit.flags.empty()); // GCC writes its flags there, Clang its name and version
        CHECK(detail::changedLayout(before, read(first, flags, nullptr)).empty());
        CHECK(detail::changedLayout(before, read(renamed, flags, nullptr)) == "game::World");
        CHECK(detail::changedLayout(before, read(grown, flags, nullptr)) == "Point");
        CHECK(detail::changedLayout(before, read(retyped, flags, nullptr)) == "game::World");
    }
    // Compressed, so unreadable here: it must not pass as "no types changed".
    CHECK(detail::execute(
        {"/bin/sh", "-c", "cd " + detail::quote(dir.path()) + " && ${CXX:-c++} -std=c++11 -g -gz -c a.cpp -o a.o"},
        dir.path("log")));
    detail::Layouts types;
    bool broken = false;
    CHECK(!detail::readLayouts(dir.path("a.o"), types, nullptr, &broken));
    CHECK(broken);
    broken = false;
    CHECK(!detail::readLayouts(dir.path("a.cpp"), types, nullptr, &broken)); // not a program
    CHECK(!broken);
}

// More sections than the file header can count, as a large object file of a game engine has.
static void manySections()
{
    const test::Directory dir("hrcpp unit big");
    std::string pad = "__asm__(\"";
    for (int i = 0; i < 66000; ++i)
        pad += ".pushsection .pad" + std::to_string(i) + ",\\\"a\\\"\\n.popsection\\n";
    pad += "\");\n";
    const auto build = [&](const std::string& value) {
        dir.write("a.cpp", pad + "struct World { int ticks; } world;\nint scale = " + value + ";\n");
        CHECK(detail::execute({"/bin/sh", "-c",
                               "cd " + detail::quote(dir.path()) +
                                   " && ${CXX:-c++} -std=c++11 -g -gdwarf-4 -fdata-sections -c a.cpp -o a.o"},
                              dir.path("log")));
        return detail::readStarts(dir.path("a.o"));
    };
    const detail::Starts before = build("1");
    CHECK(detail::changedStart(before, build("5"), {}) == "scale");
    detail::Layouts types;
    bool broken = false;
    CHECK(detail::readLayouts(dir.path("a.o"), types, nullptr, &broken));
    CHECK(!broken && types.count("World"));
}

// A constructor's calls are followed from file to file, through every way a name is defined.
static void globalConstructors()
{
    const test::Directory dir("hrcpp unit calls");
    const auto build = [&](const std::string& name, const std::string& text) {
        dir.write(name + ".cpp", text);
        CHECK(detail::execute({"/bin/sh", "-c",
                               "cd " + detail::quote(dir.path()) + " && ${CXX:-c++} -std=c++11 -O0 -fPIC -c " + name +
                                   ".cpp -o " + name + ".o"},
                              dir.path("log")));
        return std::make_pair(dir.path(name + ".o"), detail::readStarts(dir.path(name + ".o")));
    };
    const std::map<std::string, detail::Starts> objects = {
        build("a", "int make(); int global = make();"), build("b", "int first(); int make() { return first(); }"),
        build("c", "int second(); __attribute__((weak)) int make() { return second(); }")};
    detail::Calls known;
    const std::set<std::string> reached = detail::constructed(objects, known);
    CHECK(reached.count("_Z4makev") && reached.count("_Z5firstv") && reached.count("_Z6secondv"));
    CHECK(detail::constructed(objects, known) == reached); // from what is now known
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

int main()
{
    paths();
    compilerText();
    files();
    processes();
    lostExitStatus();
    delays();
    logColors();
    layouts();
    manySections();
    globalConstructors();
    ownObjects();
#ifdef __x86_64__
    roomForJump();
#endif
    std::puts("OK");
}

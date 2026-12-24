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

int main()
{
    paths();
    compilerText();
    files();
    processes();
    lostExitStatus();
    delays();
    logColors();
    std::puts("OK");
}

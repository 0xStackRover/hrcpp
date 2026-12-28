#!/bin/sh
# usage: setup_test.sh path/to/hrcpp
# "hrcpp" alone on a plain Make project and on a CMake one. Every kind of edit is accepted:
# code is patched in, anything that cannot be patched restarts the program with its saved state.
set -eu
hrcpp=$(realpath "$1")
include=$(cd "$(dirname "$0")/../include" && pwd)
dir=$(mktemp -d)
export TMPDIR="$dir"
group=
app=
trap 'test -z "$app" || kill "$app" 2>/dev/null; test -z "$group" || kill -TERM "-$group" 2>/dev/null || true; rm -rf "$dir"' EXIT

wait_for() { # $1: pattern, $2: file
    i=0
    until grep -q "$1" "${2:-out.log}" 2>/dev/null; do
        i=$((i + 1))
        [ $i -lt 900 ] || { echo "FAILED: no '$1'"; grep -v ^tick out.log | tail -30; tail -3 out.log; exit 1; }
        sleep 0.1
    done
}
start() {
    setsid "$hrcpp" > out.log 2>&1 < /dev/null &
    group=$!
}
stop() {
    kill -TERM "-$group" 2>/dev/null || true
    wait "$group" 2>/dev/null || true
    group=
}
project() { # $1: directory
    mkdir "$dir/$1" && cd "$dir/$1"
    cat > world.h <<'END'
struct World
{
    int ticks;
    int step;
};
int advance(World&);
END
    printf '#include "world.h"\nint advance(World& w) { return w.ticks += w.step; }\n' > world.cpp
    cat > main.cpp <<'END'
#include "world.h"
#include <cstdio>
#include <cstdlib>
#include <unistd.h>

static World world = {0, 1};

extern "C" void hrcpp_save(const char* path)
{
    std::FILE* file = std::fopen(path, "w");
    std::fprintf(file, "%d", world.ticks);
    std::fclose(file);
}

int main()
{
    if (const char* state = std::getenv("HRCPP_STATE"))
    {
        std::FILE* file = std::fopen(state, "r");
        if (file && std::fscanf(file, "%d", &world.ticks) == 1) std::printf("restored %d\n", world.ticks);
        if (file) std::fclose(file);
        std::remove(state);
    }
    for (;;)
    {
        std::printf("tick %d pid %d\n", advance(world), static_cast<int>(getpid()));
        std::fflush(stdout);
        usleep(50000);
    }
}
END
}
edits() {
    wait_for "^tick 20 "
    pid=$(awk '/^tick/ {print $4; exit}' out.log)
    # 1. code: patched in place
    sed -i 's/w.ticks += w.step/w.ticks += 1000 * w.step/' world.cpp
    wait_for "patched 1 object"
    sleep 1
    ! grep -q restarting out.log || { echo "FAILED: restarted for a code change"; exit 1; }
    # 2. layout: restarted, same process id, state carried over
    sed -i 's/    int step;/    int step;\n    double speed;/' world.h
    wait_for "restarting: the layout of World changed"
    wait_for "^restored [0-9]\{4,\}"
    wait_for "attached:.*"
    sleep 1
    [ "$(awk '/^tick/ {print $4}' out.log | sort -u)" = "$pid" ] || { echo "FAILED: other process"; exit 1; }
    # 3. and patching works on in the new run
    sed -i 's/1000 \* w.step/5000000 * w.step/' world.cpp
    wait_for "^tick [0-9]\{7,\} "
}

project make
printf 'app: main.o world.o\n\t$(CXX) main.o world.o -o app $(LDLIBS)\n%%.o: %%.cpp world.h\n\t$(CXX) $(CXXFLAGS) -c $< -o $@\n' > Makefile
start
edits
grep -q '^build = make' .hrcpp
# 4. a library linked in: a build file changed, so everything is built and it starts over
sed -i 's/$(LDLIBS)/$(LDLIBS) -lm/; s/-o app/-Wl,--no-as-needed -o app/' Makefile
wait_for "restarting: the build files changed"
wait_for "restored [0-9]*"
stop
echo "ok make"

# The same edits when your build tool runs by itself and hrcpp only watches.
project external
flags='-g -gdwarf-4 -fPIC -ffunction-sections -fpatchable-function-entry=16 -fno-inline'
printf 'app: main.o world.o\n\t$(CXX) -rdynamic main.o world.o -o app\n%%.o: %%.cpp world.h\n\t$(CXX) '"$flags"' -c $< -o $@\n' > Makefile
make -s
setsid "$hrcpp" -o . -- ./app > out.log 2>&1 < /dev/null &
group=$!
wait_for "^tick 20 "
sed -i 's/w.ticks += w.step/w.ticks += 1000 * w.step/' world.cpp
make -s
wait_for "patched 1 object"
sed -i 's/    int step;/    int step;\n    double speed;/' world.h
make -s
wait_for "restarting: the layout of World changed"
wait_for "^restored [0-9]\{4,\}"
stop
echo "ok external build"

# Typed input reaches the program, and a restart returns to the folder it started in.
project input
cat > main.cpp <<'END'
#include "world.h"
#include <cstdio>
#include <string>
#include <iostream>
#include <unistd.h>

int main(int, char** argv)
{
    World world = {0, 1};
    char here[4096];
    std::printf("in %s %s\n", getcwd(here, sizeof here), argv[0]);
    if (chdir("/") != 0) return 1;
    for (std::string line; std::getline(std::cin, line); std::fflush(stdout))
        std::printf("got %s %d\n", line.c_str(), advance(world));
}
END
printf 'app: main.o world.o\n\t$(CXX) main.o world.o -o app\n%%.o: %%.cpp world.h\n\t$(CXX) $(CXXFLAGS) -c $< -o $@\n' > Makefile
mkfifo keys
setsid "$hrcpp" > out.log 2>&1 < keys &
group=$!
exec 3> keys
wait_for "attached"
echo hello >&3
wait_for "got hello 1"
sed -i 's/    int step;/    int step;\n    double speed;/' world.h
wait_for "restarting: the layout of World changed"
i=0
until [ "$(grep -c '^in ' out.log)" = 2 ]; do
    echo again >&3
    i=$((i + 1))
    [ $i -lt 100 ] || { echo "FAILED: nothing after restart"; exit 1; }
    sleep 0.2
done
[ "$(grep '^in ' out.log | sort -u | wc -l)" = 1 ] || { echo "FAILED: other folder"; grep '^in ' out.log; exit 1; }
exec 3>&-
stop
echo "ok input"

# The module the library compiles itself: a layout change swaps the whole module.
project module
mkdir game
cat > game/game.cpp <<'END'
struct Item
{
    int a;
};
HR_EXPORT int value()
{
    static Item item = {1};
    return item.a;
}
END
cat > host.cpp <<'END'
#define HRCPP_IMPLEMENTATION
#include "hrcpp.h"
#include <cstdio>

int main()
{
    hrcpp::HotReloader reloader;
    reloader.setPatching(true);
    reloader.addSourceDirectory("game");
    if (!reloader.build()) return 1;
    for (;;)
    {
        reloader.update();
        auto value = reloader.function<int()>("value");
        std::printf("value %d\n", value());
        std::fflush(stdout);
        usleep(100000);
    }
}
END
c++ -std=c++11 -I"$include" host.cpp -o host -pthread -ldl
setsid ./host > out.log 2>&1 < /dev/null &
group=$!
wait_for "value 1"
printf 'struct Item\n{\n    double pad[8];\n    int a;\n};\nHR_EXPORT int value()\n{\n    static Item item = {{0}, 7};\n    return item.a;\n}\n' > game/game.cpp
wait_for "value 7"
stop
echo "ok module layout"

# An engine as a shared library, found by a relative path: patched, not restarted.
project shared
echo 'int tick(int);' > engine.h
printf '#include "engine.h"\nint tick(int v) { return v + 1; }\n' > engine.cpp
cat > main.cpp <<'END'
#include "engine.h"
#include <cstdio>
#include <unistd.h>
int main()
{
    for (;;)
    {
        std::printf("tick %d\n", tick(1));
        std::fflush(stdout);
        usleep(100000);
    }
}
END
printf 'app: main.o libengine.so\n\t$(CXX) main.o -L. -lengine -Wl,-rpath,. -o app\nlibengine.so: engine.o\n\t$(CXX) -shared engine.o -o libengine.so\n%%.o: %%.cpp engine.h\n\t$(CXX) $(CXXFLAGS) -c $< -o $@\n' > Makefile
start
wait_for "tick 2"
sed -i 's/v + 1/v + 41/' engine.cpp
wait_for "tick 42"
grep -q restarting out.log && { echo "FAILED: restarted"; cat out.log; exit 1; }
stop
echo "ok shared library"

# Edits a patch alone would ignore: each must still reach the running program.
project starts
cat > game.cpp <<'END'
#include <string>
#include <vector>
#include "built.h"
Near near_one;
Far far_one; // its constructor is in another file
static const int defaults[] = {1, 2, 3};
std::vector<int> table(defaults, defaults + 3);
static double same(double value)
{
    return value;
}
double scale = same(1.5);
int speed = 5;
inline int extra = 1;
std::string word = "alpha";
const char* title()
{
    static std::string text;
    text = word + std::to_string(extra) + std::to_string(speed) + " " + std::to_string(table.back()) + " " +
           std::to_string(static_cast<int>(scale * 10)) + " " +
           std::to_string(near_one.value) + std::to_string(far_one.value);
    return text.c_str();
}
END
cat > built.h <<'END'
struct Near
{
    int value;
    Near() : value(1) {}
};
struct Far
{
    int value;
    Far();
};
END
printf '#include "built.h"\nint deeper();\nFar::Far() : value(deeper() + 0) {}\n' > far.cpp
printf 'int deeper()\n{\n    return 2;\n}\n' > deep.cpp
cat > main.cpp <<'END'
#include <cstdio>
#include <unistd.h>
const char* title();

int main()
{
    for (;;)
    {
        std::printf("title %s\n", title());
        std::fflush(stdout);
        usleep(100000);
    }
}
END
printf 'app: main.o game.o far.o deep.o\n\t$(CXX) main.o game.o far.o deep.o -o app\n%%.o: %%.cpp built.h\n\t$(CXX) -std=c++17 $(CXXFLAGS) -c $< -o $@\n' > Makefile
start
wait_for "title alpha15"
sed -i 's/speed = 5/speed = 9/' game.cpp
wait_for "title alpha19"
wait_for "restarting: the starting value of speed changed"
sed -i 's/extra = 1/extra = 4/' game.cpp
wait_for "title alpha49"
sed -i 's/word = "alpha"/word = "omega"/' game.cpp
wait_for "title omega49"
# a constant table and a number, both with zero bytes in them
sed -i 's/{1, 2, 3}/{1, 2, 9}/' game.cpp
wait_for "title omega49 9 15"
sed -i 's/same(1.5)/same(2.5)/' game.cpp
wait_for "title omega49 9 25"
# constructors of globals, in the same file and in another
sed -i 's/value(1)/value(3)/' built.h
wait_for "title omega49 9 25 32"
sed -i 's/+ 0/+ 2/' far.cpp
wait_for "title omega49 9 25 34"
# and in a file that only the constructor's own file calls into
sed -i 's/return 2/return 3/' deep.cpp
wait_for "title omega49 9 25 35"
sed -i 's/title %s/now %s/' main.cpp
wait_for "now omega49 9 25 35"
wait_for "restarting: main changed"
stop
echo "ok starting values and main"

# Plugins the program opens while it runs, two of them with the same function names.
project plugins
for one in a b; do
    cat > $one.cpp <<END
static int calls;
int ${one}_total = 0;
extern "C" int plugin_update() { return ++calls * 0 + 1; }
END
done
cat > main.cpp <<'END'
#include <cstdio>
#include <dlfcn.h>
#include <unistd.h>

int main()
{
    usleep(300000); // opened well after the start
    void* a = dlopen("./liba.so", RTLD_NOW);
    void* b = dlopen("./libb.so", RTLD_NOW);
    if (!a || !b) return 1;
    for (int tick = 0;; ++tick)
    {
        if (b && access("close-b", F_OK) == 0) dlclose(b), b = nullptr;
        typedef int (*Update)();
        const int first = reinterpret_cast<Update>(dlsym(a, "plugin_update"))();
        const int second = b ? reinterpret_cast<Update>(dlsym(b, "plugin_update"))() : 0;
        std::printf("plugins %d %d\n", first, second);
        std::fflush(stdout);
        usleep(100000);
    }
}
END
printf '.SECONDARY:\nall: app liba.so libb.so\napp: main.o\n\t$(CXX) -rdynamic main.o -o app -ldl\nlib%%.so: %%.o\n\t$(CXX) -shared $< -o $@\n%%.o: %%.cpp\n\t$(CXX) $(CXXFLAGS) -c $< -o $@\n' > Makefile
printf 'watch = .\nbuild = sleep 1; make\nobjects = .\nrun = ./app\n' > .hrcpp
flags='-g -gdwarf-4 -fPIC -ffunction-sections -fpatchable-function-entry=16 -fno-inline'
if echo 'int x;' | ${CXX:-g++} -fsemantic-interposition -x c++ -c - -o probe.o 2>/dev/null; then
    flags="$flags -fsemantic-interposition"
fi
rm -f probe.o
export CXXFLAGS="$flags"
make -s
start
wait_for "plugins 1 1"
wait_for "loaded .*libb.so"
sed -i 's/0 + 1;/0 + 5;/' a.cpp
wait_for "plugins 5 1"
grep -q "restarting" out.log && { echo "FAILED: restarted"; cat out.log; exit 1; }
touch close-b
wait_for "plugins 5 0"
sed -i 's/0 + 5;/0 + 9;/' a.cpp
wait_for "plugins 9 0"
stop
unset CXXFLAGS
echo "ok plugins"

# The library's own build takes a while; a plugin closed meanwhile must not be written to.
project closing
cat > a.cpp <<'END'
extern "C" int plugin_update() { return 1; }
END
cat > main.cpp <<'END'
#define HRCPP_IMPLEMENTATION
#include "hrcpp.h"
#include <cstdio>
#include <dlfcn.h>
#include <unistd.h>

int main()
{
    hrcpp::HotReloader reloader;
    if (!reloader.loadConfig()) return 1;
    reloader.update(); // attaches, so that what is opened next is a plugin
    void* a = dlopen("./liba.so", RTLD_NOW);
    for (;;)
    {
        reloader.update();
        if (a && access("close-a", F_OK) == 0) dlclose(a), a = nullptr;
        std::printf("open %d\n", a ? reinterpret_cast<int (*)()>(dlsym(a, "plugin_update"))() : 0);
        std::fflush(stdout);
        usleep(100000);
    }
}
END
printf '.SECONDARY:\nall: app liba.so\napp: main.o\n\t$(CXX) -rdynamic main.o -o app -pthread -ldl\nlib%%.so: %%.o\n\t$(CXX) -shared $< -o $@\n%%.o: %%.cpp\n\t$(CXX) -std=c++11 -I$(HRCPP) $(CXXFLAGS) -c $< -o $@\n' > Makefile
printf 'watch = .\nbuild = sleep 2; make HRCPP=%s\nobjects = .\n' "$include" > .hrcpp
export CXXFLAGS="$flags"
make -s HRCPP="$include"
setsid ./app > out.log 2>&1 < /dev/null &
group=$!
wait_for "open 1"
wait_for "loaded .*liba.so"
sed -i 's/return 1;/return 7;/' a.cpp
wait_for "changed ./a.cpp"
touch close-a
wait_for "patched"
wait_for "unloaded"
# Forgotten first: its old address may hold something else by now, such as the patch itself.
[ "$(grep -o 'unloaded\|patched' out.log | head -1)" = unloaded ] ||
    { echo "FAILED: patched a closed library"; cat out.log; exit 1; }
sleep 1
kill -0 "$group" 2>/dev/null || { echo "FAILED: crashed"; cat out.log; exit 1; }
stop
unset CXXFLAGS
echo "ok closed during build"

# A global that two plugins both define cannot be told apart: restart, never patch the wrong one.
cd "$dir/plugins"
rm -f close-b *.o *.so app
sed -i 's/^int [ab]_total = 0;/int shared_total = 0;/; s/return ++calls \* 0 + [0-9]*;/return ++calls * 0 + 1 + shared_total;/' a.cpp b.cpp
export CXXFLAGS="$flags"
make -s
start
wait_for "plugins 1 1"
wait_for "loaded .*libb.so"
sed -i 's/0 + 1 + /0 + 2 + /' a.cpp
wait_for "restarting: two loaded libraries define shared_total"
wait_for "plugins 2 1"
stop
unset CXXFLAGS
echo "ok namesakes"

# A thread that never leaves a function would keep its old code for good.
project stuck
cat > game.cpp <<'END'
#include <cstdio>
#include <unistd.h>
int other() { return 1; }
void forever()
{
    for (;;)
    {
        std::printf("work %d %d\n", 1, other());
        std::fflush(stdout);
        usleep(100000);
    }
}
END
printf '#include <thread>\n#include <unistd.h>\nvoid forever();\nint main() { std::thread worker(forever); for (;;) usleep(100000); }\n' > main.cpp
printf 'app: main.o game.o\n\t$(CXX) main.o game.o -o app -pthread\n%%.o: %%.cpp\n\t$(CXX) -std=c++11 $(CXXFLAGS) -c $< -o $@\n' > Makefile
start
wait_for "work 1 1"
sed -i 's/other() { return 1; }/other() { return 2; }/' game.cpp
wait_for "work 1 2"
sleep 8 # the loop's own code did not change: it stays
grep -q restarting out.log && { echo "FAILED: restarted for an unchanged loop"; cat out.log; exit 1; }
sed -i 's/%d\\n", 1/%d\\n", 3/' game.cpp
wait_for "restarting: a thread is still running the old forever()"
wait_for "work 3 2"
stop
echo "ok never-ending loop"

# The same where the loop that never ends is the one calling the library's update().
project own
cat > main.cpp <<'END'
#define HRCPP_IMPLEMENTATION
#include "hrcpp.h"
#include <cstdio>
#include <unistd.h>
void run(hrcpp::HotReloader& reloader)
{
    for (;;)
    {
        reloader.update();
        std::printf("own %d\n", 1);
        std::fflush(stdout);
        usleep(100000);
    }
}
int main()
{
    hrcpp::HotReloader reloader;
    reloader.loadConfig();
    run(reloader);
}
END
printf 'app: main.o\n\t$(CXX) -rdynamic main.o -o app -pthread -ldl\n%%.o: %%.cpp\n\t$(CXX) -std=c++11 -I$(HRCPP) $(CXXFLAGS) -c $< -o $@\n' > Makefile
printf 'watch = .\nbuild = make -s HRCPP=%s\nobjects = .\n' "$include" > .hrcpp
export CXXFLAGS="$flags"
make -s HRCPP="$include"
setsid ./app > out.log 2>&1 < /dev/null &
group=$!
wait_for "own 1"
sed -i 's/%d\\n", 1/%d\\n", 3/' main.cpp
wait_for "restarting: a thread is still running the old run("
wait_for "own 3"
# a function that only takes a hrcpp type is the program's own: added, then changed
sed -i 's/^void run(/static int extra(hrcpp::HotReloader\&) { return 5; }\n&/; s/%d\\n", 3/%d\\n", extra(reloader)/' main.cpp
wait_for "own 5"
sed -i 's/return 5;/return 6;/' main.cpp
wait_for "own 6"
stop
unset CXXFLAGS
echo "ok own loop"

# A program that someone else started.
if command -v gdb > /dev/null; then
    project attached
    printf 'int step() { return 1; }\n' > game.cpp
    printf '#include <cstdio>\n#include <unistd.h>\nint step();\nint main() { for (;;) { std::printf("step %%d\\n", step()); std::fflush(stdout); usleep(100000); } }\n' > main.cpp
    printf 'app: main.o game.o\n\t$(CXX) main.o game.o -o app\n%%.o: %%.cpp\n\t$(CXX) $(CXXFLAGS) -c $< -o $@\n' > Makefile
    printf 'watch = .\nbuild = make CXXFLAGS="%s"\nobjects = .\n' "$flags" > .hrcpp
    make -s CXXFLAGS="$flags"
    ./app > app.log 2>&1 < /dev/null &
    app=$!
    setsid "$hrcpp" attach $app > out.log 2>&1 < /dev/null &
    group=$!
    wait_for "attached to the program\|cannot attach"
    if grep -q "cannot attach" out.log; then
        echo "skipped attach: not allowed here"
    else
        sed -i 's/return 1/return 2/' game.cpp
        wait_for "patched" app.log
        wait_for "step 2" app.log
        sed -i 's/step %d/next %d/; s/int step();/int step(); int extra = 7;/' main.cpp
        wait_for "restarting: main changed" app.log
        wait_for "next 2" app.log
        kill -0 $app || { echo "FAILED: the program is gone"; exit 1; }
    fi
    stop
    kill $app
    app=
    echo "ok attach"
fi

# C, not only C++: the same one command.
project plain_c
printf 'int step(void) { return 1; }\n' > game.c
printf '#include <stdio.h>\n#include <unistd.h>\nint step(void);\nint main(void) { int n = 0; for (;;) { printf("frame %%d step %%d\\n", ++n, step()); fflush(stdout); usleep(100000); } }\n' > main.c
printf 'app: main.o game.o\n\t$(CC) main.o game.o -o app\nclean:\n\trm -f app *.o\n' > Makefile
setsid "$hrcpp" > out.log 2>&1 < /dev/null &
group=$!
wait_for "step 1"
sed -i 's/return 1/return 2/' game.c
wait_for "step 2"
grep -q restarting out.log && { echo "FAILED: restarted"; cat out.log; exit 1; }
stop
echo "ok C"

# A build that puts -fPIE last: said at the start, and a change restarts.
project pie
printf 'int seen = 0;\nint step() { return 1; }\n' > world.cpp
printf '#include <cstdio>\n#include <unistd.h>\nextern int seen;\nint step();\nint main() { for (;;) { seen += step(); std::printf("step %%d\\n", step()); std::fflush(stdout); usleep(100000); } }\n' > main.cpp
printf 'app: main.o world.o\n\t$(CXX) main.o world.o -o app\n%%.o: %%.cpp\n\t$(CXX) $(CXXFLAGS) -fPIE -c $< -o $@\n' > Makefile
# Only where such objects really cannot be linked so: Clang's usually can.
make -s CXXFLAGS="$flags"
if ! ${CXX:-c++} -shared main.o world.o -o probe.so 2> /dev/null; then
    start
    wait_for "was built without -fPIC"
    sed -i 's/return 1/return 2/' world.cpp
    wait_for "step 2"
    stop
    echo "ok position independent executable objects"
fi

# Objects built without the flags: say so instead of doing nothing.
project stale
printf 'app: main.o world.o\n\t$(CXX) main.o world.o -o app\n%%.o: %%.cpp world.h\n\t$(CXX) $(CXXFLAGS) -c $< -o $@\n' > Makefile
make -s
printf 'watch = .\nbuild = make\nobjects = .\nrun = ./app\n' > .hrcpp
start
wait_for "error: .*app was not built for patching"
stop
# and the Makefile's own compiler is kept
rm .hrcpp
sed -i '1i CXX = c++ -DKEPT' Makefile
"$hrcpp" init > /dev/null
grep -q 'CXX="c++ -DKEPT -g' .hrcpp || { echo "FAILED: compiler replaced"; cat .hrcpp; exit 1; }
echo "ok stale objects"

# The library with a build command: a build file change means build it all and start over.
project library
sed -i 's/    for (;;)/    hrcpp::HotReloader reloader;\n    reloader.loadConfig();\n    for (;;)/; s/        usleep(50000);/        reloader.update();\n        usleep(50000);/' main.cpp
sed -i '1i #define HRCPP_IMPLEMENTATION\n#include "hrcpp.h"' main.cpp
printf 'app: main.o world.o\n\t$(CXX) -rdynamic main.o world.o -o app -pthread -ldl\n%%.o: %%.cpp world.h\n\t$(CXX) -std=c++11 -g -gdwarf-4 -fPIC -ffunction-sections -fpatchable-function-entry=16 -fno-inline -I"$(HRCPP)" -c $< -o $@\n' > Makefile
printf 'watch = .\nbuild = make HRCPP=%s\nobjects = .\n' "$include" > .hrcpp
make -s HRCPP="$include"
setsid ./app > out.log 2>&1 < /dev/null &
group=$!
wait_for "^tick 20 "
echo '# changed' >> Makefile
wait_for "restarting: the build files changed"
stop
echo "ok library build files"

if command -v cmake > /dev/null; then
    project cmake
    printf 'cmake_minimum_required(VERSION 3.10)\nproject(game CXX)\nadd_executable(app main.cpp world.cpp)\n' > CMakeLists.txt
    start
    edits
    # a type a patch brought in is watched too
    printf '#include "world.h"\nstruct Item { int a; };\nstatic Item* item = new Item();\nint advance(World& w) { return w.ticks += 1 + item->a; }\n' > world.cpp
    wait_for "changed ./world.cpp"
    sleep 3
    printf '#include "world.h"\nstruct Item { double pad[8]; int a; };\nstatic Item* item = new Item();\nint advance(World& w) { return w.ticks += 2 + item->a; }\n' > world.cpp
    wait_for "restarting: the layout of Item changed"
    stop
    # a second program in the project, sharing a header: its main() stays out of the patch
    printf '#include "world.h"\nint main() { return 0; }\n' > check.cpp
    echo 'add_executable(check check.cpp)' >> CMakeLists.txt
    echo 'run = .hrcpp-build/app' >> .hrcpp
    start
    wait_for "^tick 20 "
    printf '// both include this\n' >> world.h
    wait_for "patched [12] object"
    ! grep -qE "compile failed|multiple definition|restarting" out.log || { echo "FAILED: second program"; exit 1; }
    [ "$(grep -c 'attached:' out.log)" = 1 ] || { echo "FAILED: the helper attached elsewhere"; exit 1; }
    stop
    [ ! -e app ] && [ ! -d build ] || { echo "FAILED: built outside .hrcpp-build"; exit 1; }
    echo "ok cmake"
fi

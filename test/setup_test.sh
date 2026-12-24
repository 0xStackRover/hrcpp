#!/bin/sh
# usage: setup_test.sh path/to/hrcpp
# "hrcpp" alone on a plain Make project and on a CMake one. Every kind of edit is accepted:
# code is patched in, anything that cannot be patched restarts the program with its saved state.
set -eu
hrcpp=$(realpath "$1")
dir=$(mktemp -d)
export TMPDIR="$dir"
group=
trap 'test -z "$group" || kill -TERM "-$group" 2>/dev/null || true; rm -rf "$dir"' EXIT

wait_for() { # $1: pattern
    i=0
    until grep -q "$1" out.log 2>/dev/null; do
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
flags='-g -fPIC -fpatchable-function-entry=16 -fno-inline'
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

if command -v cmake > /dev/null; then
    project cmake
    printf 'cmake_minimum_required(VERSION 3.10)\nproject(game CXX)\nadd_executable(app main.cpp world.cpp)\n' > CMakeLists.txt
    start
    edits
    stop
    [ ! -e app ] && [ ! -d build ] || { echo "FAILED: built outside .hrcpp-build"; exit 1; }
    echo "ok cmake"
fi

#!/bin/sh
# usage: program_test.sh path/to/hrcpp
# A program with worker threads, built by make, patched while it runs: once by the hrcpp command
# (no code in the program) and once by the library.
set -eu
hrcpp=$(realpath "$1")
repo=$(cd "$(dirname "$0")/.." && pwd)
dir=$(mktemp -d)
export TMPDIR="$dir"
group=
trap 'test -z "$group" || kill -TERM "-$group" 2>/dev/null || true; rm -rf "$dir"' EXIT
cd "$dir"

wait_for() { # $1: pattern
    i=0
    until grep -q "$1" out.log 2>/dev/null; do
        i=$((i + 1))
        [ $i -lt 600 ] || { echo "FAILED: no '$1'"; tail -20 out.log; exit 1; }
        sleep 0.1
    done
}
start() { # in its own process group
    setsid "$@" > out.log 2>&1 < /dev/null &
    group=$!
}
stop() {
    kill -TERM "-$group" 2>/dev/null || true
    wait "$group" 2>/dev/null || true
    group=
}

mkdir src engine
cat > src/game.h <<'END'
int step();
int untouched();
extern long score;
END
cat > src/game.cpp <<'END'
#include "game.h"
long score = 0;
static int amount() { return 1; }
int step() { return amount(); }
END
printf 'int untouched() { return 7; }\n' > src/other.cpp
# code in a shared library of the program is patched too
printf 'int speed() { return 1; }\n' > engine/speed.cpp
cat > src/main.cpp <<'END'
#include "game.h"
#include <cstdio>
#include <thread>
#include <unistd.h>
#ifdef USE_LIBRARY
#define HRCPP_IMPLEMENTATION
#include "hrcpp.h"
#endif
int speed();

// Workers call the edited functions without pause, so patches land while they are running.
static void worker()
{
    for (;;)
        if (step() < 0 || speed() < 0) return;
}

int main()
{
#ifdef USE_LIBRARY
    hrcpp::HotReloader reloader;
    if (!reloader.loadConfig()) return 1;
#endif
    for (int i = 0; i < 4; ++i)
        std::thread(worker).detach();
    for (long tick = 0;; ++tick)
    {
#ifdef USE_LIBRARY
        reloader.update();
#endif
        score += step();
        std::printf("pid %d tick %ld step %d speed %d score %ld other %d\n", static_cast<int>(getpid()), tick,
                    step(), speed(), score, untouched());
        std::fflush(stdout);
        usleep(50000);
    }
}
END
flags='-g -gdwarf-4 -O1 -fPIC -ffunction-sections -fpatchable-function-entry=16 -fno-inline'
# Clang older than 11 has no -fsemantic-interposition and needs none.
if echo 'int x;' | ${CXX:-g++} -fsemantic-interposition -x c++ -c - -o probe.o 2>/dev/null; then
    flags="$flags -fsemantic-interposition"
fi
rm -f probe.o
cat > Makefile <<END
FLAGS = $flags \$(EXTRA)
app: main.o game.o other.o libengine.so
	\$(CXX) -rdynamic main.o game.o other.o -o \$@ -pthread -ldl -L. -lengine -Wl,-rpath,\$(CURDIR)
libengine.so: speed.o
	\$(CXX) -shared speed.o -o \$@
%.o: src/%.cpp src/game.h
	\$(CXX) \$(FLAGS) -c \$< -o \$@
speed.o: engine/speed.cpp
	\$(CXX) \$(FLAGS) -c \$< -o \$@
END

# Checks a run in progress: every edit arrives in the same process, and the score carries on.
edit_and_check() {
    wait_for "tick 10 step 1 speed 1"
    pid=$(awk '/^pid/ {print $2; exit}' out.log)
    sed -i 's/return 1; }/return 100; }/' src/game.cpp
    wait_for "step 100 speed 1"
    sed -i 's/return 1; }/return 5; }/' engine/speed.cpp
    wait_for "step 100 speed 5"
    value=100
    for next in 101 102 103 104 105 106 107 108; do
        sed -i "s/return $value; }/return $next; }/" src/game.cpp
        wait_for "step $next speed 5"
        value=$next
    done
    # a broken edit leaves the program running the old code
    cp src/game.cpp good.cpp
    echo nonsense >> src/game.cpp
    sleep 2
    cp good.cpp src/game.cpp
    sed -i "s/return $value; }/return 200; }/" src/game.cpp
    wait_for "step 200 speed 5"
    awk -v pid="$pid" '/^pid/ {
        if ($2 != pid) { print "FAILED: restarted"; exit 1 }
        if ($10 < last) { print "FAILED: score reset"; exit 1 }
        if ($12 != 7) { print "FAILED: untouched changed"; exit 1 }
        last = $10 }' out.log
}
fresh() {
    stop
    rm -f ./*.o libengine.so app out.log
    sed -i 's/return [0-9]*; }/return 1; }/' src/game.cpp engine/speed.cpp
}

# 1. the command runs the build and patches: the program contains nothing of hrcpp
printf 'watch = src\nwatch = engine\nobjects = .\nbuild = make\nrun = ./app\n' > .hrcpp
make -s
start "$hrcpp"
edit_and_check
grep -qE '^\[hrcpp [0-9:]{8}\.[0-9]{3}\] changed .*game\.cpp' out.log || { echo "FAILED: no timestamped log"; exit 1; }
grep -q 'error: build failed' out.log
if grep -q "$(printf '\033')\[3" out.log; then echo "FAILED: color codes in a log file"; exit 1; fi
# Ctrl+C detaches: the program keeps running. (The shell ignores SIGINT for background jobs.)
pid=$(awk '/^pid/ {print $2; exit}' out.log)
kill -INT "$group"
wait "$group" || true
group=
wait_for detached
kill -0 "$pid" || { echo "FAILED: detach stopped the program"; exit 1; }
kill "$pid"
echo "ok command"
if command -v script > /dev/null; then
    fresh
    make -s
    start script -qfc "'$hrcpp' -b true -- true" /dev/null
    wait_for "$(printf '\033')\[32m\[hrcpp .*started"
    stop
    echo "ok colors"
fi

# 2. your build tool runs by itself; hrcpp only watches its object files
fresh
make -s
start "$hrcpp" -o . -- ./app
wait_for "tick 10 step 1 speed 1"
sed -i 's/return 1; }/return 42; }/' src/game.cpp
make -s
wait_for "step 42 speed 1"
[ "$(awk '/^pid/ {print $2}' out.log | sort -u | wc -l)" = 1 ] || { echo "FAILED: restarted"; exit 1; }
echo "ok external build"

# 3. the same .hrcpp, with the program patching itself through the library
fresh
make -s EXTRA="-DUSE_LIBRARY -I$repo/include"
start ./app
edit_and_check
stop
echo "ok library"

# 4. and that program started by the command: one build per change, one of the two patches it
fresh
make -s EXTRA="-DUSE_LIBRARY -I$repo/include"
sed -i "s|^build = make|build = make EXTRA='-DUSE_LIBRARY -I$repo/include'|" .hrcpp
start "$hrcpp"
edit_and_check
[ "$(grep -c '\[hrcpp\] replaced' out.log)" -le 12 ] || { echo "FAILED: patched twice"; grep hrcpp out.log; exit 1; }
stop
echo "ok both"

#!/bin/sh
# The command on an engine-like CMake project: C++20, static libraries, no exceptions or RTTI,
# statics, a global with a constructor, hidden functions, its own operator new, a thread that
# blocks signals. Every edit must end in the new behaviour, by a patch or by a restart.
set -eu
hrcpp=${1:?usage: engine_test.sh path/to/hrcpp}
repo=$(cd "$(dirname "$0")/.." && pwd)
dir=$(mktemp -d)
group=
trap 'if [ -n "$group" ]; then kill -TERM "-$group" 2>/dev/null || true; fi; rm -rf "$dir"' EXIT
cd "$dir"

wait_for() { # $1: pattern
    i=0
    until grep -q "$1" out.log 2>/dev/null; do
        i=$((i + 1))
        [ $i -lt 900 ] || { echo "FAILED: no '$1'"; grep -v '^frame' out.log | tail -30; tail -3 out.log; exit 1; }
        sleep 0.1
    done
}
edit() { # $1: sed expression, $2: file; then wait for what follows in the log
    : > seen
    : > out.log
    sed -i "$1" "$2"
}
patched() {
    wait_for '\] patched '
    ! grep -q restarting out.log || { echo "FAILED: restarted"; grep -v '^frame' out.log; exit 1; }
}

mkdir -p core scene player
cat > CMakeLists.txt <<'END'
cmake_minimum_required(VERSION 3.16)
project(game LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
add_compile_options(-Wall -Wextra -Werror -fno-exceptions -fno-rtti)
find_package(Threads REQUIRED)
add_library(core STATIC core/core.cpp core/memory.cpp)
add_library(scene STATIC scene/scene.cpp)
target_include_directories(core PUBLIC core)
target_link_libraries(scene PUBLIC core)
add_executable(player player/main.cpp)
target_link_libraries(player PRIVATE scene Threads::Threads)
END
cat > core/core.h <<'END'
#pragma once
namespace core
{
    enum class State { Idle, Run };
    void Start();
    int Config();
    int NextId();
    int Step();
    int Hidden();
    struct Spawner { int spawned; Spawner(); };
    extern Spawner spawner;
    extern State state;
}
END
cat > core/core.cpp <<'END'
#include "core.h"
#include <cstdlib>
namespace core
{
    namespace
    {
        struct Settings { int value = 3; };
        Settings* instance = nullptr;
        int registered = 0;
    }
    Spawner::Spawner() : spawned(0)
    {
        if (++registered != 1) std::abort(); // registered twice
    }
    Spawner spawner;
    State state = State::Run;
    void Start() { instance = new Settings; }
    int Config() { return instance->value; }
    int NextId()
    {
        static int id = 0;
        return ++id;
    }
    int booted = 0;
    __attribute__((constructor)) static void Boot() { booted = 1; }
    int Step() { return 1; }
    __attribute__((visibility("hidden"))) int Hidden() { return 10; }
}
END
# An allocator that works only once its heap is built, as an engine's often does.
cat > core/memory.cpp <<'END'
#include <atomic>
#include <cstdlib>
#include <new>
namespace
{
    struct Heap
    {
        std::atomic<char*> at;
        Heap() : at(static_cast<char*>(std::malloc(std::size_t{1} << 26))) {}
    };
    Heap heap __attribute__((init_priority(101)));
}
void* operator new(std::size_t size) { return heap.at.fetch_add(static_cast<long>((size + 31) & ~std::size_t{15})); }
void operator delete(void*) noexcept {}
void operator delete(void*, std::size_t) noexcept {}
END
cat > scene/scene.h <<'END'
#pragma once
namespace scene { int Update(); }
END
cat > scene/scene.cpp <<'END'
#include "scene.h"
#include "core.h"
namespace scene { int Update() { return core::Step() * 100 + core::Hidden(); } }
END
cat > player/main.cpp <<'END'
#include "../scene/scene.h"
#include "core.h"
#include <csignal>
#include <cstdio>
#include <thread>
#include <unistd.h>

int main()
{
    core::Start();
    if (access("block", F_OK) == 0)
        std::thread([] {
            sigset_t all;
            sigfillset(&all);
            pthread_sigmask(SIG_BLOCK, &all, nullptr);
            for (;;) pause();
        }).detach();
    for (;;)
    {
        std::printf("frame update %d config %d id %d spawned %d state %d\n", scene::Update(), core::Config(),
                    core::NextId(), ++core::spawner.spawned, static_cast<int>(core::state));
        std::fflush(stdout);
        usleep(50000);
    }
}
END

: > out.log
setsid "$hrcpp" > out.log 2>&1 < /dev/null &
group=$!
wait_for "frame update 110 config 3 id 40 "

# A file with statics and a constructed global: what was not edited goes on using them.
edit 's/int Step() { return 1; }/int Step() { return 2; }/' core/core.cpp
patched
wait_for "frame update 210 config 3 id \([0-9]*\) spawned \1 "
! grep -q "id [1-9] " out.log || { echo "FAILED: a static started again"; exit 1; }
echo "ok statics and constructors kept"

edit 's/State state = State::Run;/&\n    int seed = std::rand();/' core/core.cpp
wait_for "restarting: how a global is initialised changed"
wait_for "frame update 210 config 3 "
echo "ok new global"

edit 's/booted = 1;/booted = 2;/' core/core.cpp
wait_for "restarting: " # Clang may fold it into the starting value
wait_for "frame update 210 config 3 "
echo "ok constructor function"

edit 's/return ++id;/return id += 2;/' core/core.cpp
wait_for "restarting: a changed function uses a variable only its file can see"
wait_for "id 2 "
echo "ok edited static user"

edit 's/return 10;/return 11;/' core/core.cpp
wait_for "restarting: a function with hidden visibility changed"
wait_for "frame update 211 "
echo "ok hidden visibility"

edit 's/enum class State { Idle, Run };/enum class State { Idle, Walk, Run };/' core/core.h
wait_for "restarting: the layout of core::State changed"
wait_for "state 2"
echo "ok enum reordered"

: > block
edit 's/int Step() { return 2; }/int Step() { return 3; }/' core/core.cpp
patched # the thread is not there yet
wait_for "frame update 311 "
edit 's/int id = 0;/int id = 5;/' core/core.cpp # restarts, and now the thread is started
wait_for "restarting: "
wait_for "frame update 311 config 3 id 31 "
started=$(date +%s)
edit 's/int Step() { return 3; }/int Step() { return 4; }/' core/core.cpp
wait_for "restarting: a thread would not pause"
wait_for "frame update 411 "
[ $(($(date +%s) - started)) -lt 30 ] || { echo "FAILED: the program stood still"; exit 1; }
echo "ok thread that blocks signals"

kill -TERM "-$group"
group=

# The library itself, in such a project.
printf '#define HRCPP_IMPLEMENTATION\n#include "hrcpp.h"\n' > only.cpp
${CXX:-c++} -std=c++20 -fno-exceptions -fno-rtti -Wall -Wextra -Werror -I"$repo/include" -c only.cpp -o only.o
echo "ok no exceptions"

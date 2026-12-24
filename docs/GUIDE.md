# User guide

- [Which mode do I need?](#which-mode-do-i-need)
- [Restart on every save](#restart-on-every-save)
- [Reload inside a running program](#reload-inside-a-running-program)
- [A game engine, step by step](#a-game-engine-step-by-step)
- [`.hrcpp` and command options](#hrcpp-and-command-options)
- [Library reference](#library-reference)
- [Troubleshooting](#troubleshooting)

Linux only ([platform status](PLATFORMS.md)). Install first:

```bash
curl -fsSL https://raw.githubusercontent.com/0xStackRover/hrcpp/master/install.sh | sh
```

## Which mode do I need?

| You want | Use | Code changes |
|---|---|---|
| The program restarted after each save | `hrcpp` command | none |
| Code swapped while it runs, hrcpp compiles | library | a few lines |
| The same, your build system compiles | library with `setBuildCommand` | a few lines |

## Restart on every save

1. Go to your project directory and run `hrcpp init`.
2. Open `.hrcpp`. Check `build`, and set `run` to your program.
3. Run `hrcpp`. Save a file: it builds, then restarts the program. Ctrl+C stops.

To run it in the background, use `hrcpp -d`, read `.hrcpp.log`, and end it with
`hrcpp stop` in the same directory.

## Reload inside a running program

Split your program in two:

- the **host** stays running and owns every long-lived thing;
- the **module** is the code you edit, in its own directory.

Follow [the library example](../examples/library), or the engine walkthrough
below. Three rules keep reloading safe:

1. Keep state in the host and pass it to the module.
2. Do not keep pointers into the module. Look functions up again after a reload.
3. Stop any thread the module started before it is replaced.

## A game engine, step by step

The engine is a shared library, the gameplay code is a second one, and your
build system compiles both. Create these four files.

`CMakeLists.txt`

```cmake
cmake_minimum_required(VERSION 3.16)
project(game CXX)
set(CMAKE_CXX_STANDARD 17)
find_package(hrcpp REQUIRED)

add_library(engine SHARED engine/engine.cpp)
target_include_directories(engine PUBLIC engine)

# The part that is reloaded.
add_library(gameplay MODULE game/gameplay.cpp)
target_link_libraries(gameplay PRIVATE engine)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(gameplay PRIVATE -fno-gnu-unique) # or it may not unload
endif()

add_executable(game main.cpp)
target_link_libraries(game PRIVATE engine hrcpp::hrcpp)
```

`engine/engine.h`, the engine and the state that survives a reload:

```cpp
#pragma once

struct World
{
    int frame;
    float x;
};

void draw(const World& world);
```

`engine/engine.cpp`

```cpp
#include "engine.h"

#include <cstdio>

void draw(const World& world)
{
    std::printf("frame %d x %.1f\n", world.frame, world.x);
    std::fflush(stdout);
}
```

`game/gameplay.cpp`, the code you edit while the game runs:

```cpp
#include "engine.h"

extern "C" void update(World* world)
{
    world->x += 1.0f;
    draw(*world);
}
```

`main.cpp`, the host:

```cpp
#define HRCPP_IMPLEMENTATION
#include "hrcpp.h"

#include "engine.h"

#include <thread>

int main()
{
    hrcpp::HotReloader reloader;
    reloader.addSourceDirectory("game");
    reloader.setBuildCommand("cmake --build build --target gameplay", "build/libgameplay.so");
    if (!reloader.build()) return 1;

    World world = {0, 0.0f}; // owned by the host
    for (;;)
    {
        reloader.update();
        if (auto* update = reloader.function<void(World*)>("update"))
        {
            ++world.frame;
            update(&world);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }
}
```

Build and run from the project directory, since the paths are relative to it:

```bash
cmake -S . -B build -DCMAKE_PREFIX_PATH="$HOME/.local"
```

```bash
cmake --build build && ./build/game
```

Now change `1.0f` to `10.0f` in `game/gameplay.cpp` and save. `x` grows faster,
and `frame` keeps counting.

As your game grows: restart after changing `World` or anything else both sides
share, and after changing engine code. Add each directory of gameplay code with
`addSourceDirectory`.

## `.hrcpp` and command options

One `key = value` per line. Lines starting with `#` are comments. The file is
read only when you give neither `-b` nor `--`.

| Key | Option | Meaning |
|---|---|---|
| `watch` | `-w DIR` | directory to watch, repeatable (default `.`) |
| `exclude` | `-x NAME` | skip files and directories with this name |
| `extension` | `-e EXT` | also watch this extension |
| `build` | `-b CMD` | command to run after a change, with `sh` |
| `run` | `-- PROGRAM ARGS` | program to restart after a good build |
| | `-d` | run in the background |

`.hrcpp` runs commands: read it before using it in a project you did not write.
If your build writes source files into a watched directory, `exclude` them, or it
rebuilds forever.

## Library reference

| Call | Does |
|---|---|
| `addSourceDirectory(dir, recursive)` | watch and compile the sources in `dir` |
| `removeSourceDirectory(dir)` | stop watching it |
| `addIncludeDirectory(dir)` / `remove…` | header search path, also watched |
| `addCompileOption(option)` / `remove…` | passed to the compiler |
| `addLinkOption(option)` / `remove…` | passed to the link |
| `addWatchExtension(ext)` | also watch these files |
| `setBuildCommand(command, library)` | your build makes the library |
| `setCompiler(compiler)` | e.g. `"ccache g++"` |
| `setJobs(n)` | files compiled at once |
| `setPatching(true)` | patch functions, keep globals (x86-64, before the first build) |
| `onReload(callback)` | runs after new code loads, before the old unloads |
| `build()` | build and load now; `false` on failure |
| `update()` | call every frame; `true` when new code was loaded |
| `function<Signature>(name)` / `symbol(name)` | look up an `extern "C"` function |
| `error()` | why the last build or load failed, empty if it did not |
| `version()` / `compiledFiles()` | loads so far / files the last build compiled |

`HR_EXPORT` marks an entry point. When hrcpp compiles the module it needs no
include; with your own build command, write `extern "C"` or include `hrcpp.h`.

## Troubleshooting

| You see | Cause and fix |
|---|---|
| Nothing happens after a save | The file is outside the watched directories, or its extension is not watched (`-e`, `addWatchExtension`). Big trees are checked less often, up to every 2 s. |
| `compile failed` | The compiler's messages follow. The old code keeps running. |
| `no source files found` | No `.cpp`, `.cc` or `.cxx` in the source directories. |
| `function(...)` returns `nullptr` | The function is not `extern "C"` / `HR_EXPORT`, or its name differs. |
| Old behaviour after a reload | The library was not unloaded: build it with `-fno-gnu-unique` (GCC), and stop the module's threads. |
| Crash after a reload | A pointer, vtable, `std::function` or string literal from the old module is still in use, or a shared struct changed. Restart. |
| `the build command did not produce ...` | The second argument of `setBuildCommand` is not the file your build writes. |
| `cannot patch: ... changed size` | Call `build()`, which reloads and resets the module. |
| `cannot start: a daemon already runs here` | Run `hrcpp stop` there, or remove a `.hrcpp.pid` or `.hrcpp.log` that is a link. |

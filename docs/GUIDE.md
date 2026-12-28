# User guide

- [Which mode do I need?](#which-mode-do-i-need)
- [Restart on every save](#restart-on-every-save)
- [Patch the running program](#patch-the-running-program)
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
| Changed C++ functions replaced, no restart | `hrcpp` command with `objects` | none, only build flags |
| The program restarted after each save | `hrcpp` command | none |
| Code swapped while it runs, hrcpp compiles | library | a few lines |
| The same, your build system compiles | library with `setBuildCommand` | a few lines |

## Restart on every save

1. Go to your project directory and run `hrcpp init`.
2. Open `.hrcpp`. Check `build`, and set `run` to your program.
3. Run `hrcpp`. Save a file: it builds, then restarts the program. Ctrl+C stops.

To run it in the background, use `hrcpp -d`, read `.hrcpp.log`, and end it with
`hrcpp stop` in the same directory.

## Patch the running program

In a Make or CMake project, run one command (C and C++, x86-64):

```bash
hrcpp
```

The first run writes `.hrcpp` with the build flags patching needs, builds, starts
your program and keeps watching. CMake gets its own `.hrcpp-build` directory;
Make rebuilds your objects once with the extra flags, so run `make -B` before you
ship. If the build makes several programs, name one with `run = ...`.

**What an edit does.** hrcpp picks one:

| You change | hrcpp |
|---|---|
| Code | patches the running program; globals keep their values |
| `main`, or a global's starting value or constructor, including what the constructor calls in other files | restarts it: neither can be taken over while running. Calls through a virtual function or a function pointer are not followed |
| A plugin opened with `dlopen` | patches that plugin, not others with the same names |
| The members or layout of a type | restarts it |
| A build file, flags, a linked library | builds everything and restarts it |
| Anything else it cannot patch in | restarts it, and says why |

**Limits.**

- A function that is already running keeps its old body until it is called again. For `main`
  hrcpp restarts; a loop in another thread's function it cannot see, so keep the work in a
  function the loop calls. Statics inside patched functions start over.
- A restart loses state unless you save it (below).
- Plugins: after its first patch a plugin stays loaded even if your program closes it, and
  its names become visible to plugins opened later. Link plugins with
  `-Wl,-Bsymbolic-functions` if several export the same names. Two that define the same
  global variable restart the program instead.
- A CMake project is built with `-O2` added, not as your usual build type.
- C and C++ on x86-64 only.

**Large programs.** Measured on 4 cores with a generated project of 500 files (75 MB
program): 19 s once to read its types in the background, 4 s from saving one file to
patched, and for a header every file includes, the full rebuild plus 8 s. Types are read
in one thread for the program, so that first number grows with its size. It has not been
tried on a real engine.

**Keeping state across a restart.** Define this in your program. It is called
before a restart, and the new run finds the file in `HRCPP_STATE`:

```cpp
extern "C" void hrcpp_save(const char* path);       // write your state to `path`
// at startup:
if (const char* path = std::getenv("HRCPP_STATE")) { /* read it, then remove it */ }
```

It may be called from another thread, so guard data your program is changing.

**Another build tool.** Compile with
`-g -gdwarf-4 -fPIC -ffunction-sections -fpatchable-function-entry=16 -fno-inline -fsemantic-interposition`
(Clang older than 11 has no last flag), link with `-rdynamic`, keep symbols, no
link-time optimisation, and write `.hrcpp`:

```
watch = src
build = GameGen build
objects = build
run = ./build/game
```

Leave `build` out if your tool already rebuilds on its own: hrcpp then only
watches the object files. hrcpp reads the debug information (DWARF 2 to 5) to
check that types kept their layout; without `-g`, or with compressed sections
(`-gz`), it restarts and does not patch.

If your build adds `-fPIE` after those flags, its object files cannot go into a
patch: hrcpp says so at the start. Put `-fPIC` last, for example with a compiler
wrapper: `#!/bin/sh` then `exec g++ "$@" -fPIC`.

**Then edit:**

```
[hrcpp 13:45:01.004] attached: 812 replaceable functions, watching 96 object files
[hrcpp 13:45:02.120] changed src/game.cpp
[hrcpp 13:45:02.121] building: make -j
[hrcpp 13:45:03.402] built in 1281 ms
[hrcpp 13:45:03.560] patched 1 object file(s) in 140 ms
```

A terminal shows errors in red, changes in yellow and results in green.
`NO_COLOR=1` turns colors off. **Ctrl+C detaches**: hrcpp exits and your program
keeps running. `hrcpp stop` or `kill` stops both.

**A program that is already running**, built with the flags above:

```sh
hrcpp attach <pid>      # in the directory of .hrcpp; needs gdb
```

gdb loads hrcpp into the program, and its lines appear in the program's output.
Stopping `hrcpp` leaves the program running. It refuses when the build has
changed files since the program was linked. Linux may forbid attaching
(`kernel.yama.ptrace_scope`).

To choose the moment of the swap yourself, for example between frames, use the
library. It reads the same `.hrcpp`:

```cpp
hrcpp::HotReloader reloader;
reloader.loadConfig();             // watch, objects, build
while (running) { reloader.update(); /* ... */ }
```

**What a patch does not do**

- Code that uses a `static`, anonymous-namespace or hidden variable keeps
  running as it was, with its values. Editing such a function restarts.
- A patch runs no constructors. A new or changed global that has to be
  constructed restarts.
- Build development binaries with default visibility. Hidden functions cannot
  be patched: a change to one, or to code in another library that calls it,
  restarts.
- A thread that blocks `SIGRTMAX-3`, as some libraries' workers do, cannot be
  paused: hrcpp restarts instead of patching.
- Threads are paused with a real-time signal (`SIGRTMAX-3`) and looked through
  with another (`SIGRTMAX-4`): do not use or block them. A `sleep` or
  `epoll_wait` in progress may return early.
- A thread still inside a changed function five seconds after a patch, such as a
  loop that never returns, would keep the old code: hrcpp restarts.

## CMake presets

`hrcpp` writes a plain `cmake -S . -B .hrcpp-build` step. A project that needs
a preset's settings can use one that inherits them, with a `.hrcpp` of its own:

```json
{ "name": "hotreload", "inherits": "dev", "binaryDir": "${sourceDir}/.hrcpp-build",
  "cacheVariables": {
    "CMAKE_CXX_FLAGS": "-g -gdwarf-4 -fPIC -ffunction-sections -fpatchable-function-entry=16 -fno-inline -fsemantic-interposition",
    "CMAKE_EXE_LINKER_FLAGS": "-rdynamic" } }
```

```
build = cmake --preset hotreload && cmake --build .hrcpp-build -j 8
objects = .hrcpp-build
```

The same flags go in `CMAKE_C_FLAGS` for C sources. Do not turn on
`CMAKE_INTERPROCEDURAL_OPTIMIZATION`: with it every edit restarts.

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
| `objects` | `-o DIR` | object files of your build: patch instead of restart, repeatable |
| `run` | `-- PROGRAM ARGS` | program to start, and restart unless `objects` is set |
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
| `patchProgram(objectDir)` | patch this program itself from rebuilt object files |
| `setBuildCommand(command)` | with `patchProgram`, build when a source changes |
| `loadConfig(path)` | read `.hrcpp` |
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
| `restarting: cannot read the types` | Compile with `-g`, without `-gz`. |
| `restarting: a thread is still running the old ...` | Expected for a loop that never returns. Move what you edit into a function the loop calls. |
| `... was built without -fPIC` | Your build adds `-fPIE` after `-fPIC`; put `-fPIC` last. |
| `restarting: main changed` or `... starting value ... changed` | Expected: a patch cannot show these edits. Save your state with `hrcpp_save`. |
| `restarting: two loaded libraries define ...` | Two plugins share a global name; give each its own. |
| `no replaceable functions` | The program was built without `-fpatchable-function-entry=16`, or was stripped. |
| `cannot patch: a thread would not pause` | A thread blocks `SIGRTMAX-3`. |
| `undefined symbol` while patching | Link the program with `-rdynamic`. |
| `cannot patch: ... changed size` | Call `build()`, which reloads and resets the module. |
| `cannot start: a daemon already runs here` | Run `hrcpp stop` there, or remove a `.hrcpp.pid` or `.hrcpp.log` that is a link. |

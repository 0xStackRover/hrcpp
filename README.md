# hrcpp

Live reload for C++. Save a file and see the change, without restarting by hand.

- **`hrcpp` command**: like nodemon or air. Watches your sources, runs your
  build (CMake, Make, anything) and restarts your program. No code changes.
- **`hrcpp.h` library**: swaps new code into the running program, keeping its
  state. For game engines, servers, simulations and other long-running apps.
  One header, incremental parallel builds.

Linux, C++11 and later, GCC or Clang. A development tool, not for shipping to users.

## Install

Needs CMake 3.16+ and GCC or Clang.

```bash
git clone https://github.com/0xStackRover/hrcpp
./hrcpp/install.sh                        # into ~/.local
sudo ./hrcpp/install.sh /usr/local        # or for everyone
```

This installs the `hrcpp` command, `hrcpp.h`, and the files CMake and
`pkg-config` look for. To remove it, delete those from the prefix.

## The command

In your project:

```bash
hrcpp -w src -w include -b "cmake --build build -j" -- ./build/app --port 8080
```

It rebuilds on any change to C, C++ or CMake files and Makefiles. If the build
fails, the old program keeps running. Hidden directories and CMake build trees
are not watched; skip others with `-x NAME`. The program's standard input is
closed.

### As a daemon

```bash
hrcpp -d -w src -b "make app" -- ./app    # returns at once
tail -f .hrcpp.log                        # build and program output
hrcpp stop                                # stops the program too
```

There is one daemon per directory: run `stop` where you started it. It does not
start again after a reboot.

## In your build scripts

The command works with any build system. Add a `watch` target and everyone on
the project gets it.

CMake (`cmake --build build --target watch`):

```cmake
find_program(HRCPP hrcpp)
if(HRCPP)
    add_custom_target(watch
        COMMAND ${HRCPP} -w ${CMAKE_SOURCE_DIR}/src
                -b "${CMAKE_COMMAND} --build ${CMAKE_BINARY_DIR} --target app"
                -- $<TARGET_FILE:app>
        USES_TERMINAL VERBATIM)
endif()
```

Make (`make watch`):

```make
watch:
	hrcpp -w src -b "$(MAKE) app" -- ./app
```

Premake (`premake5 watch`):

```lua
newaction {
    trigger = "watch",
    description = "Rebuild and restart on change",
    execute = function()
        os.execute('hrcpp -w src -b "premake5 gmake2 && make" -- ./bin/Debug/app')
    end
}
```

## Use it

Copy `include/hrcpp.h` into your project. In **one** `.cpp` file:

```cpp
#define HRCPP_IMPLEMENTATION
#include "hrcpp.h"

hrcpp::HotReloader reloader;
reloader.addSourceDirectory("game");   // the code to reload, apart from your program's own
reloader.build();                      // first load, blocks

while (running)
{
    reloader.update();                 // compiles in the background, swaps here
    if (auto* tick = reloader.function<void(State*)>("tick")) tick(&state);
}
```

Code to reload marks its entry points. It needs no include:

```cpp
HR_EXPORT void tick(State* state) { /* ... */ }
```

(Include `hrcpp.h` there too if your editor complains about `HR_EXPORT`.)

With other build systems, `pkg-config --cflags --libs hrcpp` gives the flags
for an installed copy. With CMake, use either

```cmake
add_subdirectory(hrcpp)            # a copy of this repository
# or: find_package(hrcpp 0.3 REQUIRED)   # after `cmake --install build`
target_link_libraries(your_app PRIVATE hrcpp::hrcpp)
```

## Function patching

By default a reload swaps the whole module, so its globals reset. With patching,
only the recompiled files are linked and the old functions are redirected to
them (x86-64 only):

```cpp
reloader.setPatching(true);   // before the first build()
reloader.build();
auto* tick = reloader.function<void()>("tick"); // stays valid across patches
```

- Non-static globals keep their values. A changed initial value shows only
  after `build()`, which reloads and resets everything.
- `static` variables, those in functions or anonymous namespaces included,
  reset when their file is recompiled.
- Constructors of the globals in a recompiled file run again. The values are
  restored, but side effects repeat and what they allocate leaks.
- A global or vtable that changes size is refused: call `build()`. A changed
  layout of **heap** objects is **not** detected and corrupts them, so call
  `build()` after changing a class's members.
- No other thread may be running module code during `update()`.
- Module functions are built with `-fno-inline`, so they run slower. In files
  that share a name, stored pointers to `static` functions keep the old code.

## Large codebases

- Only changed files, and files that include a changed header, are recompiled,
  `setJobs` at a time (default: one per core). Watching and compiling happen off
  your thread.
- The first build of each run compiles everything. `setCompiler("ccache g++")`
  makes that fast.
- Watch only the code you are editing. Build the rest as usual and give it to
  the module with `addLinkOption` (`-Lbuild`, `-lengine`). Use a shared library
  if the host uses it too, or each gets its own copy of its globals.
- Every source in the watched directories is linked into one module, so keep
  `main()` and tests elsewhere.

## Compiler and C++ version

- Reloaded code is built with **your program's** standard. Override with
  `addCompileOption("-std=c++23")`.
- The compiler is `clang++` or `g++` from `PATH`, matching what built your
  program. For another one, define `HRCPP_COMPILER "g++-14"` next to
  `HRCPP_IMPLEMENTATION`, or call `setCompiler`.

## Example and tests

    cmake -S . -B build
    cmake --build build
    ctest --test-dir build --output-on-failure

Run `build/hrcpp_example`, then edit `example/game/game.cpp`.

## How it works

C++ is a compiled language, and hrcpp does not change that. It runs your
compiler **while your program is running** and loads the result. Nothing is
interpreted, and no machine code is patched in memory.

```mermaid
flowchart LR
    save([You save a file]) --> scan[Scan: file times and sizes]
    scan --> compile[Compile changed files, in parallel]
    compile --> link[Link a new .so]
    link --> load[dlopen it]
    load --> hook[onReload]
    hook --> unload[dlclose the old one]
    compile -- error --> keep[Old code keeps running]
    link -- error --> keep
```

## Architecture

The diagram above is the default module swap. With patching, the link step takes
only recompiled files, and after `dlopen` a jump is written over each old
function. Symbols are read from the library's ELF symbol table. The jumps are
removed again before anything is unloaded.

```
include/hrcpp.h        the whole library: HotReloader
tools/hrcpp.cpp        the hrcpp command
example/               a host (main.cpp) and a module (game/game.cpp)
test/                  library test and command test
CMakeLists.txt, cmake/ build, install, find_package
```

The **host** is your program and owns all long-lived state. The **module** is the
code in the watched directories, built into one shared library. They share only
`HR_EXPORT` functions, looked up by name.

**Threads.** You call `update()` from one thread. Scanning and compiling run in
the background. Loading, `onReload` and unloading run inside `update()`, on your
thread, so your code is never swapped while that thread is running it.

**When a file is recompiled.** The compiler lists each file's headers (`-MD`).
A file is rebuilt when it or one of those headers changes, or when the compile
options change. A build starts once two scans agree, so a half-saved file is not
compiled. Changing only compile or link options, or rebuilding a library you
linked, does not start one: save a source file or call `build()`.

**Loading.** Each build is a new file name in a private temporary directory, so
the loader never returns a cached copy, and a failed build cannot damage the
running one. On GCC, `-fno-gnu-unique` lets the old library really unload.

**The command** does not use any of the loading. It watches files, runs your
build command with `sh -c`, and restarts your program in its own process group.

## Rules

- **Keep state in the host.** Module globals reset on every module swap.
- Without patching, **do not keep pointers into a module.** Function pointers, vtables, string
  literals and `std::function`s die when it is unloaded. Use `onReload` to
  save or recreate them; the old code is still loaded while it runs.
- Stop any thread the module started before it is replaced (in `onReload`).
- Changing the layout of a struct shared with the host needs a host restart.
- A module that needs a library gets it through `addLinkOption`. To call
  back into the host, pass it function pointers.
- A crash inside a module still crashes the host.
- The machine running the program needs the C++ compiler.
- Use one `HotReloader` from one thread. A killed program leaves its build
  folder, `hrcpp-*`, in `$TMPDIR` or `/tmp`.

## Code graph

[Graphify](https://pypi.org/project/graphifyy/) maps the code for AI assistants. Its output is not committed.

    pip install graphifyy
    graphify update .

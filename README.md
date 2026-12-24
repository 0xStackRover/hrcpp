# hrcpp

Live reload for compiled languages. Save a file and see the change, without
restarting by hand.

- **`hrcpp` command**: like nodemon or air. Watches your sources, runs your
  build and restarts your program. C, C++, Rust, Go, Zig and anything else with
  a build command. No code changes.
- **`hrcpp.h` library**: swaps new code into a running C++ host, keeping its
  state. For game engines, servers, simulations and other long-running apps.

Linux only. A development tool, not for shipping to your users.

## Install

```bash
curl -fsSL https://raw.githubusercontent.com/0xStackRover/hrcpp/master/install.sh | sh
```

This downloads the latest source and compiles it with your `g++` or `clang++`
into `~/.local`. Run it again to upgrade. For another prefix, end with
`| sh -s -- /usr/local` (with `sudo sh`). From a clone, run `./install.sh`.

To remove it, delete `bin/hrcpp`, `include/hrcpp.h`, `share/cmake/hrcpp` and
`share/pkgconfig/hrcpp.pc` under that prefix.

## The command

```bash
cd your-project
hrcpp init      # writes .hrcpp; check it
hrcpp           # or: hrcpp -d, then hrcpp stop
```

`.hrcpp` holds what you would otherwise type, so commit it:

```
watch = src
build = cmake --build build -j
run = ./build/app --port 8080
# exclude = third_party
# extension = .proto
```

Or give everything on the command line:

```bash
hrcpp -w src -w include -b "cmake --build build -j" -- ./build/app --port 8080
```

It rebuilds on changes to C, C++, Rust, Go, Zig, D, Odin, Nim, Swift and CMake
files, Makefiles, `Cargo.toml` and `go.mod`; add others with `-e`. If the build
fails, the old program keeps running. Hidden directories and CMake and Cargo
build trees are not watched; skip others with `-x NAME`. The program's standard
input is closed. `.hrcpp` runs commands, so read it before running `hrcpp` in a
project you do not trust.

### As a daemon

```bash
hrcpp -d              # returns at once
tail -f .hrcpp.log    # build and program output
hrcpp stop            # stops the program too
```

One daemon per directory: run `stop` where you started it. It does not start
again after a reboot.

## In your build scripts

Nothing to install: CMake can fetch the latest hrcpp and add a `watch` target.

```cmake
include(FetchContent)
set(HRCPP_BUILD_TOOL ON)
FetchContent_Declare(hrcpp
    GIT_REPOSITORY https://github.com/0xStackRover/hrcpp
    GIT_TAG master)
FetchContent_MakeAvailable(hrcpp)

add_custom_target(watch
    COMMAND hrcpp_cli -w ${CMAKE_SOURCE_DIR}/src
            -b "${CMAKE_COMMAND} --build ${CMAKE_BINARY_DIR} --target app"
            -- $<TARGET_FILE:app>
    DEPENDS hrcpp_cli USES_TERMINAL VERBATIM)
```

With an installed copy, Make (`make watch`):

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

## Large engines: your build, hrcpp's reload

For a big codebase, let your build system compile and have the library load the
result. Make the code you iterate on a shared library with `extern "C"` entry
points, linked against the rest of the engine as a shared library:

```cpp
reloader.addSourceDirectory("game/src");
reloader.setBuildCommand("cmake --build build --target gameplay -j",
                         "build/libgameplay.so");
reloader.build();
while (running) reloader.update();
```

- Your build stays in charge of flags, caching and dependencies. Function
  patching does not apply: each reload swaps the whole library.
- With GCC, compile that library with `-fno-gnu-unique`, or it may not unload.
- Other languages work if they produce a shared library with C functions; watch
  their files with `addWatchExtension(".rs")`. Tried with Rust (`cdylib`) and Go
  (`c-shared`). Go cannot unload, so each reload adds memory and its old
  goroutines keep running.

## The library, compiling for you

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
# or: find_package(hrcpp REQUIRED)   # after `cmake --install build`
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

## Examples and tests

[`examples/`](examples/README.md) has one for each way of using hrcpp.

    cmake -S . -B build
    cmake --build build
    ctest --test-dir build --output-on-failure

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
install.sh             installer
examples/              one per way of using it
test/                  library, patching, command and example tests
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

## License

[MIT](LICENSE)

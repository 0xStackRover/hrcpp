# hrcpp

Live reload for compiled languages. Save a file and see the change, without
restarting by hand.

- **Patching** (C and C++, x86-64): your build tool compiles, hrcpp replaces the
  changed functions in the running program. State stays.
  [How](docs/GUIDE.md#patch-the-running-program).
- **`hrcpp` command**: watches your sources and runs your build, then patches,
  or like nodemon restarts the program (C++, Rust, Go, Zig, anything with a
  build command). No code changes.
- **`hrcpp.h` library**: swaps new code into a running C++ host, keeping its
  state. For game engines, servers, simulations and other long-running apps.

**Linux only** (tested on Ubuntu 20.04 to 26.04, x86-64). macOS and native
Windows are not supported; see [platform status](docs/PLATFORMS.md). A
development tool, not for shipping to your users.

New here? Read the [user guide](docs/GUIDE.md).

## One command

In a Make or CMake project, after installing:

```bash
hrcpp
```

It sets up, builds, runs and hot reloads your program. Code changes are patched
in; anything else restarts it, with your saved state
([how](docs/GUIDE.md#patch-the-running-program)).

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
build trees are not watched; skip others with `-x NAME`. What you type reaches
the program through a pipe, so it is not a terminal. `.hrcpp` runs commands, so read it before running `hrcpp` in a
project you do not trust.

### A program that is already running

```bash
hrcpp attach <pid>    # needs gdb; see the guide
```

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
  (`c-shared`; see [the Rust example](examples/rust)). Go cannot unload, so each reload adds memory and its old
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
- A changed type layout reloads the whole module, which resets its globals. A
  global or vtable that changes size is refused: call `build()`.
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

## Documentation

| | |
|---|---|
| [User guide](docs/GUIDE.md) | getting started, engine setup, reference, troubleshooting |
| [Examples](examples/README.md) | one for each way of using hrcpp |
| [Platform status](docs/PLATFORMS.md) | what is tested, what is not supported |
| [Architecture](docs/ARCHITECTURE.md) | diagram and how a reload works |
| [Decisions](docs/adr/README.md) | why it works that way |
| [Conventions](docs/CONVENTIONS.md) | rules for the code |
| [Contributing](CONTRIBUTING.md) | build, test, propose a change |
| [Changelog](CHANGELOG.md) | what changed in each release |

## To do

- [ ] Try it on more real engines (Godot's editor patches; see [PLATFORMS](docs/PLATFORMS.md))
- [ ] Follow a global's constructor into the files it calls
- [ ] Patching for Rust and other compiled languages (today: module swap, or restart)
- [ ] macOS and Windows

## License

[MIT](LICENSE)

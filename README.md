# hrcpp

Live reload for C++. Save a file and see the change, without restarting by hand.

- **`hrcpp` command**: like nodemon or air. Watches your sources, runs your
  build (CMake, Make, anything) and restarts your program. No code changes.
- **`hrcpp.h` library**: swaps new code into the running program, keeping its
  state. For game engines, servers, simulations and other long-running apps.
  One header, incremental parallel builds.

Linux, C++11 and later, GCC or Clang. A development tool, not for shipping to users.

## The command

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build
    sudo cmake --install build

In your project:

    hrcpp -w src -w include -b "cmake --build build -j" -- ./build/app --port 8080

It rebuilds on any change to C, C++ or CMake files and Makefiles. If the build
fails, the old program keeps running. Hidden directories and CMake build trees
are not watched; skip others with `-x NAME`. The program's standard input is
closed.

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

Older toolchains may need `-pthread -ldl`. Or use CMake, with either

```cmake
add_subdirectory(hrcpp)            # a copy of this repository
# or: find_package(hrcpp 0.2 REQUIRED)   # after `cmake --install build`
target_link_libraries(your_app PRIVATE hrcpp::hrcpp)
```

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

## Rules

- **Keep state in the host.** Module globals reset on every reload.
- **Do not keep pointers into a module.** Function pointers, vtables, string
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

# hrcpp

Hot reload C++ code at runtime, for game engines or any other C++ program.
One header, C++11 and later, Linux. Needs GCC or Clang on the machine.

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
# or: find_package(hrcpp 0.1 REQUIRED)   # after `cmake --install build`
target_link_libraries(your_app PRIVATE hrcpp::hrcpp)
```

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
- A module that needs a library gets it through `addCompileOption`. To call
  back into the host, pass it function pointers.
- A crash inside a module still crashes the host.
- The machine running the program needs the C++ compiler, so this is a
  development tool, not something to ship.

## Code graph

[Graphify](https://pypi.org/project/graphifyy/) maps the code for AI assistants. Its output is not committed.

    pip install graphifyy
    graphify update .

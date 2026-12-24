# hrcpp

Hot reload C++ code at runtime, for game engines or any other C++ program.
Linux, macOS and Windows (MSVC or MinGW). C++17.

## Build and test

    cmake -S . -B build
    cmake --build build
    ctest --test-dir build --output-on-failure

Run `build/HRRuntime`, then edit `HRTest/src/game.cpp` and save.

## Use it

```cmake
add_subdirectory(hrcpp)
target_link_libraries(your_app PRIVATE hrcpp::hrcpp)
```

```cpp
#include <hrcpp/hrcpp.h>

hrcpp::HotReloader reloader;
reloader.addSourceDirectory("game/src");
reloader.addIncludeDirectory("game/include");
reloader.build();                      // first load, blocks

while (running)
{
    reloader.update();                 // compiles in the background, swaps here
    if (auto* tick = reloader.function<void(State*)>("tick")) tick(&state);
}
```

Code to reload exports its entry points:

```cpp
#include <hrcpp/module.h>
HR_EXPORT void tick(State* state) { /* ... */ }
```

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

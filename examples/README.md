# Examples

Run each from its own directory, then edit the source and save.

| Directory | Shows | Run |
|---|---|---|
| `make` | **Start here:** one command patches a Make project (x86-64) | `hrcpp` |
| `library` | Module swap inside a running program | the command below, then `./host` |
| `patching` | The same, keeping module globals (x86-64) | the command below, then `./host` |
| `engine` | Your own build command builds the module | the command below, then `./host` |
| `rust` | A module written in Rust, loaded into a C++ host | the command below, then `./host` |
| `cmake` | Restart on change, hrcpp fetched by CMake | `cmake -S . -B build && cmake --build build --target watch` |
| `daemon` | Restart on change in the background | `hrcpp -d`, `tail -f .hrcpp.log`, `hrcpp stop` |

For `library`, `patching`, `engine` and `rust` (needs `rustc`):

    c++ -std=c++17 -I../../include main.cpp -o host -pthread -ldl

`cmake` edits `src/main.cpp`; `daemon` edits `main.cpp`; `make` edits `game.cpp`; `rust` edits `game.rs`; the others edit `game/game.cpp`.

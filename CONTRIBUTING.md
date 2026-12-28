# Contributing

Read [the conventions](docs/CONVENTIONS.md) and
[the architecture](docs/ARCHITECTURE.md) first. Linux only
([platform status](docs/PLATFORMS.md)). You need CMake 3.16+ and g++ or clang++.

## Build and test

There is no CI, so **run this before every pull request**:

```bash
cmake -S . -B build -DCMAKE_CXX_FLAGS="-Wall -Wextra -Wpedantic -Wshadow"
```

```bash
cmake --build build
```

```bash
(cd build && ctest --output-on-failure)
```

Repeat with the other compiler: `CXX=clang++ cmake -S . -B build-clang`.

| Test | Covers |
|---|---|
| `unit_test` | path, file, process and parsing helpers |
| `reload_test` | module swap, incremental builds, errors |
| `build_command_test` | the user's own build command |
| `patch_test` | function patching (x86-64) |
| `soak_test` | 100 reloads with no leaked maps or files; `soak_test 1000` for more |
| `program_test` | patching a running multithreaded program: command, library, own build tool |
| `setup_test` | `hrcpp` alone on Make, CMake and C; restarts, plugins, attach (with gdb) |
| `engine_test` | an engine-like CMake project: C++20, static libraries, statics, constructors, hidden functions, blocked signals |
| `edits_test` | one edit after another to a running program: none may be ignored |
| `cli_test` | the command: restart, daemon, `init`, `.hrcpp`, bad input |
| `examples_test` | every example, `install.sh`, `find_package`, pkg-config |

For changes to threading or loading, also run with sanitizers:

```bash
cmake -S . -B build-asan -DCMAKE_CXX_FLAGS="-g -fsanitize=address,undefined"
```

```bash
cmake --build build-asan && ASAN_OPTIONS=detect_leaks=0 ./build-asan/reload_test
```

ThreadSanitizer builds (`-DCMAKE_CXX_FLAGS="-g -fsanitize=thread"`) run the
library tests, patching included. Leak detection is off under AddressSanitizer
because patching leaks by design (see the README).

## Changes

- One topic per pull request.
- A design decision that others would question gets a record in
  [docs/adr](docs/adr/README.md).
- Update the README when behaviour changes, and [PLATFORMS](docs/PLATFORMS.md)
  only with what you actually ran.

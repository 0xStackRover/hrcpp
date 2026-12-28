# Platform support

| Platform | Status | Evidence |
|---|---|---|
| Ubuntu 20.04, x86-64 | **Tested** | GCC 9.4, Clang 10 |
| Ubuntu 22.04, x86-64 | **Tested** | GCC 11.4, Clang 14 |
| Ubuntu 24.04, x86-64 | **Tested** | GCC, Clang 18, C++11/17/23 |
| Ubuntu 26.04, x86-64 | **Tested** | GCC 15.2, Clang 21 |
| Other glibc Linux distributions | Expected to work, not tested | |
| Windows with WSL2 | Expected to work, not tested | It runs a Linux kernel |
| Linux on ARM64 | Not tested | Function patching is x86-64 only |
| musl Linux (Alpine) | Not tested | |
| **macOS** | **Not supported** | The build stops with an error |
| **Windows** (native) | **Not supported** | The build stops with an error |

The Ubuntu runs for 20.04, 22.04 and 26.04 were in containers, last on 2026-12-25.
There is no automatic check, so run the tests after changing anything
([CONTRIBUTING](../CONTRIBUTING.md)).

## Why Ubuntu passing says nothing about macOS

macOS needs different code, not only a different compiler:

| Used here | macOS needs |
|---|---|
| ELF symbol tables (`elf.h`) for patching | Mach-O parsing |
| `dlinfo`/`link.h` for load addresses | the `dyld` API |
| `-fno-gnu-unique`, `-Wl,-Bsymbolic`, `-Wl,--wrap` | different linker options, no `--wrap` |
| `st_mtim` | `st_mtimespec` |
| writable code with `mprotect` | code-signing rules forbid it on Apple silicon |

The `hrcpp` command and the module swap are a small port. Function patching is a
large one. Native Windows needs `LoadLibrary`, different file locking and
process control: a separate port.

## Large programs

Tried on Godot's editor (2026-12-25, GCC 13, 4 cores, built with SCons): 429,000
replaceable functions in 2,848 object files. Attaching took 5 s and reading
74,000 types 23 s, in the background. An edit to `scene_tree.cpp` was in the
running editor 40 s after the save, nearly all of it SCons; the patch itself took
2.4 s. Its global constructors reach 278 functions (0.1%) in 52 files, so
editing one of those restarts it; finding them takes 0.2 s a patch (2026-12-28).
A first edit made while the object files are still being read waits for that,
about 3 minutes in an unoptimised build of hrcpp. Godot appends `-fPIE`, so it needs the compiler wrapper in the
[guide](GUIDE.md).

Other compiled languages: C is patched like C++. Rust is loaded as a module.

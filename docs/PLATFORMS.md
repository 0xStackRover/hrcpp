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

The Ubuntu runs for 20.04, 22.04 and 26.04 were in containers, last on 2026-12-24.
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

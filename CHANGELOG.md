# Changelog

## 0.6.0 (2026-12-25)

- `hrcpp` alone sets up and hot reloads a Make or CMake project.
- A change that cannot be patched restarts the program, keeping the state it
  saves with `hrcpp_save`.
- Patches shared libraries and `dlopen` plugins, not only the program.
- Restarts for edits a patch would not show: type layouts, `main`, a global's
  starting value or constructor, including constant tables it is built from.
- Fixed: processes multiplying on Ubuntu 20.04, a crash with Clang 14 on Ubuntu
  22.04, libraries loaded by a relative path never being patched.
- Types of large programs are read without a temporary file.

Tested on Ubuntu 20.04, 22.04, 24.04 and 26.04, x86-64. Development use only.
Not yet tried on a real large engine.

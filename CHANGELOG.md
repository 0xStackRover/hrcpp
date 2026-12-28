# Changelog

## 0.8.0 (2026-12-28)

From a review for use in a game engine.

- **Fixed:** a patch moved unchanged code onto empty copies of its file's
  `static` data (crashes, hung job queues). That code now stays as it is;
  editing it restarts.
- **Fixed:** a patch constructed the file's globals again on the live program.
- **Fixed:** a thread that blocks signals froze the program for over a minute.
- **Fixed:** edits to hidden-visibility functions were reported as patched.
- **Fixed:** the command crashed a program with its own `operator new`.
- **Fixed:** the header did not compile with `-fno-exceptions`.
- **Fixed:** reordered enumerators were patched over stored values; `-g1` and
  `-fdebug-types-section` builds were patched without comparing types.
- **Fixed:** as a CMake subproject, the command could not find its agent with
  separate output directories, and `cmake --install` installed hrcpp
  (now `HRCPP_INSTALL`).
- **Fixed:** the generated build ran one compiler per source file.
- A change to `CMakePresets.json` is now noticed.

## 0.7.0 (2026-12-25)

- **Fixes 0.6.0:** with `readelf` 2.41 or newer (Ubuntu 24.04 and later), a member
  changed to another type of the same size was patched into the old data. hrcpp
  now reads the debug information itself, and needs no binutils.
- **Fixes 0.6.0:** an edit to the constructor of a global object was ignored.
- Reading types is about ten times faster on a large program.
- `hrcpp attach PID` patches a program that is already running (needs gdb).
- Restarts when a thread stays inside a function that changed.
- Patches programs built with ThreadSanitizer.
- Says at the start when a build's `-fPIE` keeps its objects out of patches.
- A Rust example.
- **Fixed:** a change in a function that a global's constructor reaches through
  another file was ignored.
- **Fixed:** a function of yours that takes a `hrcpp` type, such as
  `HotReloader&`, was never patched.
- **Fixed:** an object file with more than 65,279 sections restarted on every edit.
- **Fixed:** a loop that calls `update()` itself kept running its old code.
- A failed `hrcpp attach` exits with status 1.

Tried on Godot's editor.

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

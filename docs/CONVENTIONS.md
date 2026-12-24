# C++ conventions for hrcpp

## Hard rules

1. **C++11.** No newer language or library features in `include/` or `tools/`
   (no `std::make_unique`, `std::filesystem`, structured bindings).
2. **One header, no dependencies** beyond the standard library and POSIX.
3. **Never crash the host** for a user's mistake: report it through `error()`
   and keep the old code. Only the constructor throws.
4. **No shell** to run the compiler. A shell is used only for a command the user
   wrote (`setBuildCommand`, `.hrcpp`), and to record an exit status when the
   host takes it away (`execute`, which passes the words as arguments).
5. **Never load a file another user could have written**: build output stays in
   a `mkdtemp` directory.
6. No warnings with `-Wall -Wextra -Wpedantic -Wshadow`.

## Names

| Thing | Style | Example |
|---|---|---|
| Types | PascalCase | `HotReloader`, `BuildResult` |
| Functions, variables | camelCase | `compileObject` |
| Members | `m_` + PascalCase | `m_BuildDirectory` |
| Constants | UPPER_CASE | `PID_FILE` |
| Macros | `HRCPP_`, plus `HR_EXPORT` | `HRCPP_IMPLEMENTATION` |

## Layout

`clang-format -i` decides (see `.clang-format`): Allman braces, 4 spaces, 120
columns. `clang-tidy` (see `.clang-tidy`) must report nothing.

## Writing the code

- Public functions are declared with a comment saying what the caller gets.
- A comment says **why**; the code says what.
- Give data a named type rather than a `std::pair` when the fields have a
  meaning (`Stamp`, `CodeRange`).
- A function does one step. If it needs section comments, split it.
- Helpers that need no object go in `hrcpp::detail`, marked `inline`.
- Definitions in the header stay behind `HRCPP_IMPLEMENTATION`.
- Mark a deliberate limit `shortcut: <limit>, <when to change it>`.

## Tests

Every behaviour change needs a test that fails without it. Tests use `CHECK` from
`test/support.h`; there is no framework.

## Format and check

```bash
clang-format -i include/hrcpp.h tools/hrcpp.cpp test/*.cpp test/support.h
```

```bash
clang-tidy tools/hrcpp.cpp test/*.cpp -- -std=c++17 -Iinclude -DHRCPP_ROOT='"include"'
```

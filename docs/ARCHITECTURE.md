# Architecture

hrcpp is one product with two entry points. Your compiler or build tool builds;
hrcpp loads what changed into the running program.

```mermaid
flowchart TB
    edit([You save a file]) --> tool[Your build tool rebuilds the changed .o files]
    cmd[hrcpp command<br/>preloads libhrcpp_agent.so] --> engine
    lib[Your program<br/>includes hrcpp.h] --> engine
    tool --> engine[hrcpp.h engine<br/>link changed .o files into a patch]
    engine --> pause[Pause other threads]
    pause --> jump[Write jumps from old functions to new]
    jump --> run([Same process, same globals])
    engine -- error --> keep([Old code keeps running])
    engine -- cannot be patched in --> restart([Save state, start the new program])
```

| | `hrcpp` command (`tools/hrcpp.cpp`) | `HotReloader` (`include/hrcpp.h`) |
|---|---|---|
| With object files | patches the running program | patches its own program |
| Without | rebuilds and restarts it (any language) | swaps a module it compiles |
| Who picks the moment | hrcpp, when the build ends | you, at `update()` |

## Reloading a module

```mermaid
flowchart LR
    save([You save a file]) --> scan[Scan: file times and sizes]
    scan --> compile[Compile changed files, in parallel]
    compile --> link[Link a new .so]
    link --> load[dlopen it]
    load --> hook[onReload]
    hook --> unload[dlclose the old one]
    compile -- error --> keep[Old code keeps running]
    link -- error --> keep
```

The **host** is your program and owns all long-lived state. The **module** is the
code in the watched directories, built into one shared library. They share only
`HR_EXPORT` functions, looked up by name.

## Inside `hrcpp.h`

The code is in this order:

| Part | Functions |
|---|---|
| `detail`: files | `list`, `removeTree`, `stampOf`, `hasExtension`, `isBuildTree` |
| `detail`: processes | `execute`, `invoke`, `parseDependencies` |
| `detail`: patching (x86-64) | `readSymbols`, `planRedirect`, `pauseThreads`, `commit`, `restore`, `stillRunning` |
| `detail`: what changed | `readLayouts` (DWARF), `readStarts` (object files) |
| `detail`: shared by both entry points | `readConfig`, `note` |
| Settings | `add…`, `set…`, `onReload` |
| Watching | `scan`, `startScan`, `update`, `build` |
| Building | `startBuild`, `compileAndLink`, `compileObject`, `link` |
| Loading | `load`, `swapModule`, `unload` |
| Patching | `attach`, `addModules`, `refreshModules`, `updateProgram`, `startProgramPatch`, `applyPatch` |

## Threads

You call `update()` from one thread. Scanning and compiling run in the
background, on copies of the settings; only the build touches `m_Cache`, and one
build runs at a time. Loading, `onReload` and unloading run inside `update()`, on
your thread, so your code is never swapped while that thread is running it.

## When a file is recompiled

The compiler lists each file's headers (`-MD`). A file is rebuilt when it or one
of those headers changes, or when the compile options change. A build starts once
two scans agree, so a half-saved file is not compiled. Changing only link options,
or rebuilding a library you linked, does not start one: call `build()`.

## Loading

Each build is a new file name in a private temporary directory, so the loader
never returns a cached copy, and a failed build cannot damage the running one.

With patching, the link takes only recompiled files, and after `dlopen` a jump is
written over each old function. The jumps are removed again before anything is
unloaded. Symbols come from the library's ELF symbol table.

## Patching a running program

With `patchProgram`, the "module" is the program itself: `attach` records the
functions and globals of the program and its libraries, `startProgramPatch`
links the object files that differ, and `applyPatch` redirects the functions
while `pauseThreads` holds the other threads outside the bytes being written.
`tools/agent.cpp` is the helper the command preloads; it attaches before `main`.

Libraries the program opens or closes later are noticed from the loader's
counters (`refreshModules`). A patch redirects functions only in the binaries its
source was built into. Before linking, `startProgramPatch` compares type layouts,
and `main` and the globals' starting values (`readStarts`); a difference means a
restart, since a patch would corrupt memory or change nothing. Five seconds after
a patch, `stillRunning` has each thread unwind its stack, and restarts if one is
still in the old copy of a changed function.

`hrcpp attach` does with gdb what `LD_PRELOAD` does at a start.

Reasons for these choices are in [the decision records](adr/README.md).

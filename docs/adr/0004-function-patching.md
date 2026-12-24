# 0004. Function patching is opt-in

Status: accepted

## Context

Some users want globals to survive a reload.

## Decision

On x86-64, setPatching(true) links only changed files and writes a jump over each old function.

## Consequences

State and function pointers survive. It costs inlining and it cannot detect changed layouts of heap objects, so it is off by default.

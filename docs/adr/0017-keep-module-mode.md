# 0017. Keep the module mode

Status: accepted

## Context

Patching a program does not use the older mode, in which hrcpp compiles a module
and swaps it. Removing it would save about 300 lines.

## Decision

Keep it: it is the library's one-macro use, the only way on other architectures
than x86-64, and the way other compiled languages are loaded.

## Consequences

Two ways of loading code to test.

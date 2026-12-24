# 0003. Reload a shared library

Status: accepted

## Context

New code must enter a running process reliably.

## Decision

Build the watched sources into a shared library, load it under a new name with dlopen, then close the old one. Object files are reused so only changed files compile.

## Consequences

Works with any compiler and is easy to reason about. Module globals reset, and the host must not keep pointers into a module.

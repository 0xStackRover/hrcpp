# 0015. Attach through gdb

Status: accepted

## Context

A program that takes long to reach a state should not have to restart to be
patched.

## Decision

`hrcpp attach PID` has gdb set the helper's environment in the program and
`dlopen` it. gdb is needed only for this command (0001 holds for the header).

## Consequences

A restart re-executes the program in the same process, with the helper. gdb can
hang if the thread it borrows holds the allocator's lock.

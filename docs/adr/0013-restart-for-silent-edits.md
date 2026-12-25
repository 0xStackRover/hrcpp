# 0013. Restart for edits a patch would not show

Status: accepted

## Context

A patch keeps globals' values and cannot replace a function that is running.
Editing a starting value or `main` then reported success and changed nothing.

## Decision

Compare each rebuilt object file with the one the program runs: `main`, the bytes
of its global data, and the functions that construct globals. Restart if any of
them differ. Builds add `-ffunction-sections`, so other edits in `main`'s file do
not move what `main` refers to.

## Consequences

More restarts, each with a stated reason. A never-ending loop in another thread
is not detected.

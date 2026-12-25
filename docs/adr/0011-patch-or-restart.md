# 0011. Accept every edit: patch when safe, otherwise restart

Status: accepted

## Context

Any edit must be accepted, but new code cannot run on data laid out for the old
types, and a new library cannot be added to a linked program.

## Decision

Before patching, compare the types in the changed objects' debug information with
those of the running program. If a layout differs, the patch does not load, or a
build file changed, run the program's `hrcpp_save` and `exec` the rebuilt one.
When in doubt, restart. One command sets a Make or CMake project up.

## Consequences

State survives a restart only if the program saves it. Needs `-g` and `readelf`.
A function that never returns still runs its old body after a patch.

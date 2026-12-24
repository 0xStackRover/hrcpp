# 0008. Patch a running program from the build tool's object files

Status: accepted

## Context

hrcpp should replace only what changed, whatever tool builds the project, and
behave the same whether the command or the library is used.

## Decision

Link the object files the user's build rebuilt into a shared library, load it
into the running process and redirect the old functions to the new ones. The
library does this inside the program; the command loads a small helper into it
(`LD_PRELOAD`) that runs the same code. Other threads are parked with a signal
while code is rewritten.

## Consequences

Any tool that leaves `.o` files works, and no build logic lives in hrcpp. The
program must be built with room for jumps and exported symbols. Layout changes
are not detected. C and C++ on x86-64 only; other languages restart.

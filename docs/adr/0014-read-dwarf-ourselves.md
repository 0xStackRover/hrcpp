# 0014. Read the debug information ourselves

Status: accepted

## Context

Layouts came from the text `readelf` prints. Newer releases changed that text and
member types read as nothing, with no error. On a large engine it also took four
minutes.

## Decision

Parse DWARF 2 to 5 in `hrcpp.h`, one compilation unit per core. Anything it
cannot read, such as compressed sections, restarts.

## Consequences

About 300 lines to maintain; no binutils needed; 23 s on Godot's editor.

# 0010. Log to stderr, one line per event

Status: accepted

## Context

Users need to see what changed, what was built, what was patched and why it
failed, without looking for a log file.

## Decision

`detail::note` prints a timestamped line to stderr. Color only on a terminal,
and never with `NO_COLOR` set.

## Consequences

Lines mix with the program's own output. A daemon's output goes to `.hrcpp.log`.

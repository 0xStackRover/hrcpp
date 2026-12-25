# 0016. Restart when a thread stays in changed code

Status: accepted. Adds to 0013.

## Context

A patch redirects calls, so a function that never returns keeps its old code.

## Decision

Five seconds after a patch, each thread unwinds its own stack. If it is inside
the old copy of a function whose code changed, restart and name it. Unchanged
functions do not count.

## Consequences

A changed function that only runs for a long time also restarts. `SIGRTMAX-4`
is taken.

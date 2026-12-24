# 0002. Linux only, for now

Status: accepted

## Context

Loading, symbol tables and linker options differ a lot between systems, and untested code for them would be a false promise.

## Decision

Support Linux and stop the build elsewhere with a clear error.

## Consequences

Small and testable code. macOS and Windows are separate ports (docs/PLATFORMS.md).

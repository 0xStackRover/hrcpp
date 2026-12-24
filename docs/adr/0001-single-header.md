# 0001. A single header

Status: accepted

## Context

People should be able to use hrcpp by copying one file, with no paths baked in.

## Decision

Ship include/hrcpp.h; the implementation is compiled where HRCPP_IMPLEMENTATION is defined.

## Consequences

Nothing to build or link. The file is long, so it is ordered by topic and the order is documented. Every build of that one .cpp compiles the implementation.

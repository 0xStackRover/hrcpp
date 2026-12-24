# 0009. One engine for the command and the library

Status: accepted

## Context

A command that behaves differently from the library is a second product. Users
should not lose state or get other messages because of where they started hrcpp.

## Decision

Patching, `.hrcpp` parsing and logging live in `hrcpp.h`. The command and its
preloaded helper call them. A new behaviour goes in the header first.

## Consequences

The helper is a second file to install. If a program uses the library, the
helper stands down so that only one of them patches.

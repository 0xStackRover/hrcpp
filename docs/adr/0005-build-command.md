# 0005. Delegate to the user's build command

Status: accepted

## Context

Large engines have their own build systems, and other languages have their own compilers.

## Decision

setBuildCommand(command, library) runs the command and loads a copy of the library it writes.

## Consequences

hrcpp does not need to understand the project. Incremental builds are the build system's job, and patching does not apply.

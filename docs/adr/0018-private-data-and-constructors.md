# 0018. Restart for edits to code that uses a file's own data; run no constructors

Status: accepted

## Context

A patch gets its own copy of everything only its file can see: `static` variables,
anonymous namespaces, hidden globals. Redirecting every function of a rebuilt file
to the patch moved unchanged code onto those empty copies, so a stored pointer
became null and a job queue was split in two. Loading the patch also ran the
file's constructors again, on the program's live globals, while its threads ran.

## Decision

- A function that reaches such a variable is left as it is while it is unchanged.
  Editing it, or adding one, restarts the program.
- A patch runs no constructors: the program's globals are already built. A new or
  changed initialiser restarts.
- A thread that does not take the pause signal restarts the program at once.

Restarting every file that has a `static` was rejected: that is a third of
Godot's files. This rule touches 1.3% of its functions.

## Consequences

Statics keep their values across patches in program mode. Projects built with
hidden visibility restart more often. The library mode is unchanged.

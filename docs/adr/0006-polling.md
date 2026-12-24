# 0006. Poll file times and sizes

Status: accepted

## Context

Watching must work on network and container file systems and stay small.

## Decision

Scan the watched directories off the caller's thread, and build once two scans agree.

## Consequences

No platform watcher code. Very large trees cost CPU; inotify is the next step if that is measured.

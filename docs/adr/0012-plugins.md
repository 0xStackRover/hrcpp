# 0012. Patch plugins, one set of binaries per source

Status: accepted

## Context

Engines open code with `dlopen` while running. Plugins often export the same
names, can be closed again, and are usually private to whoever opened them.

## Decision

Register libraries as they appear and forget them when they close. Redirect a
function only in the binaries whose debug information names its source. Before a
patch loads, make the plugins it needs visible to it (`RTLD_GLOBAL`); if a global
name it uses is defined in two loaded libraries, restart.

## Consequences

A patched plugin stays loaded and its names are visible to later plugins. Link
plugins that share names with `-Wl,-Bsymbolic-functions`.

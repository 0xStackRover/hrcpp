# Decision records

Short records of choices that would otherwise be questioned again. Add the next
number; do not rewrite an accepted one, supersede it.

- [0001. A single header](0001-single-header.md)
- [0002. Linux only, for now](0002-linux-only.md)
- [0003. Reload a shared library](0003-module-swap.md)
- [0004. Function patching is opt-in](0004-function-patching.md)
- [0005. Delegate to the user's build command](0005-build-command.md)
- [0006. Poll file times and sizes](0006-polling.md)
- [0007. No continuous integration service](0007-no-ci.md)
- [0008. Patch a running program from the build tool's object files](0008-patch-from-object-files.md)
- [0009. One engine for the command and the library](0009-one-engine-two-entry-points.md)
- [0010. Log to stderr, one line per event](0010-log-to-stderr.md)
- [0011. Accept every edit: patch when safe, otherwise restart](0011-patch-or-restart.md)
- [0012. Patch plugins, one set of binaries per source](0012-plugins.md)
- [0013. Restart for edits a patch would not show](0013-restart-for-silent-edits.md)
- [0014. Read the debug information ourselves](0014-read-dwarf-ourselves.md)
- [0015. Attach through gdb](0015-attach-through-gdb.md)
- [0016. Restart when a thread stays in changed code](0016-restart-for-stuck-threads.md)
- [0017. Keep the module mode](0017-keep-module-mode.md)
- [0018. Run no constructors in a patch, and leave users of a file's own data](0018-private-data-and-constructors.md)

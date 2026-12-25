## graphify

This project has a knowledge graph at graphify-out/ with god nodes, community structure, and cross-file relationships.

Rules:
- When graphify-out/graph.json exists, use the graph before your first grep, search or source-file read for a codebase question, and put this rule in every subagent prompt that explores code. For a precise structural lookup, run a terse `file:line` command — `graphify def NAME`, `graphify callers NAME` / `graphify callees NAME` (add `--depth 3` for callers of callers), `graphify chain FROM TO`, `graphify importers FILE`, `graphify tests NAME`, or `graphify outline FILE`; `callers` already cross-checks with rg, so do not grep again to confirm. Use `graphify query "<question>"` for a broad question about how a feature spans files. Read raw files only for the lines these commands point to. Use `graphify path "<A>" "<B>"` for relationships and `graphify explain "<concept>"` for focused concepts. When the answer is under a Markdown heading, `graphify section "<heading>"` prints that section's text, so the .md need not be opened. These return a scoped subgraph, usually much smaller than GRAPH_REPORT.md or raw grep output.
- If graphify-out/wiki/index.md exists, use it for broad navigation instead of raw source browsing.
- Read graphify-out/GRAPH_REPORT.md only for broad architecture review or when query/path/explain do not surface enough context.
- After modifying code, run `graphify update .` to keep the graph current (AST-only, no API cost).

## Working on hrcpp

Follow `docs/CONVENTIONS.md`; build and test as in `CONTRIBUTING.md`. Read the
decision record before changing what it decided (`docs/adr/`).

- hrcpp watches and patches; the user's tool builds. Do not add build logic (0005, 0008).
- The command and the library behave the same: put behaviour in `hrcpp.h` (0009).
- Stay thin: one header, C++11, no dependencies (0001).
- While threads are paused, allocate nothing and take no lock: a paused thread may hold it.
- When a change might not be safe to patch in, restart (0011).
- Log through `detail::note`; no log files of our own (0010).
- There is no CI, and none should be added (0007).
- A new decision gets a new record; accepted ones are superseded, not rewritten.

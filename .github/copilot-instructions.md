# Instructions for AI assistants

hrcpp is a hot-reload library (`include/hrcpp.h`) and command (`tools/hrcpp.cpp`)
for Linux.

- Follow [the conventions](../docs/CONVENTIONS.md): C++11, one header, no
  dependencies, no warnings.
- Read [the architecture](../docs/ARCHITECTURE.md) and
  [decision records](../docs/adr/README.md) before changing a design.
- Build and test as in [CONTRIBUTING](../CONTRIBUTING.md). Add a test for every
  behaviour change.
- Do not add a CI workflow (ADR 0007).
- Do not claim a platform works without having run the tests on it.

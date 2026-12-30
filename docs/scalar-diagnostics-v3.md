# Forge scalar diagnostic reports

Build this optional check tool from the repository root with C++20 and OpenSSL libcrypto.

```sh
g++ -std=c++20 -Iinclude tools/scalar_diagnostics_v3.cpp -lcrypto -o scalar_diagnostics_v3
./scalar_diagnostics_v3 "$(git rev-parse HEAD)" src/main.atto < src/main.atto
python3 tests/scalar_diagnostics_v3.py ./scalar_diagnostics_v3 /path/to/atto-index "$(git rev-parse HEAD)"
```

Input is one UTF-8 scalar source unit on stdin, at most 16 KiB. Supply a
lowercase 40-digit compiler commit and a project-relative ASCII .atto path.
The tool hashes the exact input. The caller declares the build revision.
Check the build independently before trusting that declaration.

Exit 0 means scalar admission and AST validation passed. Exit 1 means a
rejection with a report. Exit 2 signals invalid input transport, an unsupported
code mapping, excessive diagnostics, or output failure. Discard any output
on exit 2. No guest code executes. This profile has no named-stage or list
support. The existing forge_scalar flags are unchanged.

For atto-index diagnostics import, wrap the emitted JSON object as report
alongside the original source string and independently supplied expected
identity. See the test for the full request. The tool reports redundant val
mut warnings in parser order and at most one terminal error. It uses unknown
positions when no reliable character column is available. No edit or policy
claim is made.

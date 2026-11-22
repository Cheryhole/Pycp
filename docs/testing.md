# Testing

Tests live under `tests/`, one directory per feature or tool. Most suites have a
`run.sh` that can be executed directly:

```sh
bash tests/type_hints/run.sh
bash tests/aot/run.sh
```

## Conventions

- Tests are executable Pycp programs or shell scripts, not a C++ unit-test
  framework.
- Assertions compare stdout/stderr/exit code with fixed expected strings.
- For small changes, run only the affected suite. Full regression is reserved
  for large or cross-cutting changes.

## AOT tests

`tests/aot/run.sh` is a two-way comparison: each fixture is run by the VM and by
the generated AOT binary, and outputs must match byte-for-byte. It covers
expressions, control flow, functions, scopes, classes, imports, match, loops,
bitwise operators, TypeHints, and diagnostics.

Subdirectories:

- `tests/aot/core/` — language fixtures;
- `tests/aot/import/` — multi-module static/dynamic linking;
- `tests/aot/project/` — multi-module example with classes, match, loops, and
  imports;
- `tests/aot/role/` — package role and sibling-import regression tests.

## Other notable suites

- `tests/argparse/` — argparse standard library;
- `tests/type_hints/` — annotation syntax, AST metadata, and typehints package;
- `tests/module_folder/` — package loading and roles;
- `tests/repl/` — interactive mode;
- `tests/capi/` — C API;
- `tests/native_args/` — native extension argument binding;
- `tests/preprocessor/` — preprocessor fixtures;
- `tests/diagnostics/` — error format.

See each `run.sh` for the exact assertions and required build artifacts.

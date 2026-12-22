# Testing

The main suite is unified:

```sh
bash tests/run.sh
```

All fixtures live under `tests/cases/`. There are no separate per-feature
`run.sh` scripts.

## Conventions

- Each comprehensive `.pycp` fixture prints a unique PASS marker.
- The shell script checks exit codes and markers; assertions stay minimal.
- Error-path tests check for a nonzero exit and an error-category keyword.
- AOT cases only verify generation, CMake build, and execution. They do not
  compare VM and AOT output byte for byte.

## Main groups

1. VM: `language.pycp`, `operators.pycp`, `objects.pycp`, `modules_stdlib.pycp`
   and focused fixtures for exceptions, diagnostics, undeclared assignment,
   and package roles.
2. Preprocessor: `preprocessor.pycp` is run with `pycp -p`.
3. Diagnostics and REPL: bad fixtures must fail with Python-like errors;
   `repl_input.txt` is piped into the interpreter.
4. Bytecode: `language.pycp` is compiled with `-c` and executed from the
   resulting `.cpycp`.
5. C API: `capi.c` is compiled against `build/dist/include` and
   `build/dist/lib`.
6. C++ interop: `PycpInteropSelfTest.cpp` checks `Owned` / `Ref`, factories,
   operator forwarding, membership, lifetime and self-reset.
7. AOT: `aot_entry.pycp` and `project/main.pycp` are generated, built and run.
   `aot_error.pycp` is generated twice, with `--mode=release` and
   `--mode=debug`, to verify that release prints only `ErrorType: message`
   while debug prints the full traceback with file and line information.

## Opt-in semantic consistency

```sh
bash tests/fixtures/object_centric/run.sh
```

This is not part of the default suite. It generates, builds and runs a dedicated
fixture and compares interpreter and AOT stdout/stderr. It covers short-circuit
`and` / `or`, `elif` condition evaluation, arithmetic, comparisons and bitwise
operators.

Keep new opt-in fixtures outside `tests/cases/` unless they are also intended
for the unified suite.

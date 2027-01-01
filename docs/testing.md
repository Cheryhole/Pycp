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

## AOT equivalence manifest

```sh
cmake --build build --target pycp-aot-equiv
cmake --build build --target pycp-aot-equiv-release
```

These targets compare the interpreter with shared and static AOT builds in both
`debug` and `release` modes. The explicit entry list lives in
`tests/equiv_manifest.txt` (parsed by `cmake/PycpAotEquivalenceCases.cmake`);
every `.pycp` under `tests/` must be registered or CMake configure fails.

Statuses:

- `entry`: must match the interpreter in both modes.
- `xfail` / `xfail-release`: declared known differences (all modes / release
  only); each entry carries a reason.
- `skip-static`: declared static-runtime capability boundary; the shared mode
  still runs and must pass.
- `skip`: declared capability boundary, excluded from execution.
- `helper`: auxiliary modules, package members, negative fixtures and `-p`
  fixtures; never treated as standalone programs.

Governance: AOT generation, CMake configure, build, missing artifact, timeout,
exit-code/stdout/stderr mismatch and XPASS all fail the target. Only statuses
declared in the manifest may produce SKIP or XFAIL; never turn an unexpected
AOT failure into SKIP, and remove obsolete XFAIL entries promptly (XPASS fails CI
to force cleanup).

## Platform responsibilities

GitHub Actions runs Linux x86_64 and Windows x86_64 (UCRT64), including the
full AOT equivalence matrix. macOS ARM64 (macOS 15+) is validated locally by the
maintainer on Apple Silicon instead of a queued GitHub Runner; before a release
candidate, record the commit SHA, toolchain versions, clean Release build,
`tests/run.sh`, `tests/fixtures/object_centric/run.sh`, AOT equivalence results
and standalone distribution run on that Mac.

### macOS ARM64 local acceptance

```sh
cd <repo>
git rev-parse HEAD
sw_vers -productVersion; uname -m
export PATH="$(brew --prefix coreutils)/libexec/gnubin:$PATH"
cmake --version; c++ --version; bison --version; flex --version

# 1) Release build (same toolchain overrides as release.yml)
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DPYCP_INSTALL_ENV=OFF \
  -DBISON_EXECUTABLE="$(brew --prefix bison)/bin/bison" \
  -DFLEX_EXECUTABLE=/usr/bin/flex
cmake --build build --parallel 3

# 2) Test gates
bash tests/run.sh
bash tests/fixtures/object_centric/run.sh
cmake --build build --target pycp-aot-equiv --parallel 3
cmake --build build --target pycp-aot-equiv-release --parallel 3

# 3) Standalone dist, signature and rpath checks
codesign --verify --strict build/dist/pycp build/dist/libPycpRuntime.dylib \
  build/dist/stdlib/*.dylib
otool -l build/dist/pycp | grep -A2 LC_RPATH     # no build-tree absolute rpath
TMP="$(mktemp -d)"; cp -R build/dist "$TMP/dist"
ROOT="$PWD"
(cd "$TMP/dist" && ./pycp "$ROOT/tests/cases/modules_stdlib.pycp" &&
  ./pycp -m aot --help >/dev/null)

# 4) Install flow (temporary prefix; PYCP_INSTALL_ENV=OFF avoids profile edits)
INF="$(mktemp -d)"
HOME="$INF/home" cmake --install build --prefix "$INF/prefix"
for f in "$INF/prefix/bin/pycp" "$INF/prefix/lib/libPycpRuntime.dylib" \
         "$INF/prefix"/bin/stdlib/*.dylib; do
  codesign --verify --strict "$f"
done
"$INF/prefix/bin/pycp" "$ROOT/tests/cases/modules_stdlib.pycp"
test -f "$INF/prefix/bin/stdlib/aot/package.mpycp"
ls "$INF/prefix/lib"/libPycpExt_*.a
PYCP_DIST="$INF/prefix" "$INF/prefix/bin/pycp" -m aot "$ROOT/tests/cases/aot_entry.pycp" "$INF/proj"
cmake -S "$INF/proj" -B "$INF/proj/build" -DPYCP_DIST="$INF/prefix" -DCMAKE_BUILD_TYPE=Release
cmake --build "$INF/proj/build" --parallel 3
"$INF/proj/build/aot_entry"
ln -s "$INF/prefix/bin/pycp" "$INF/pycp-link"
(cd "$INF" && ./pycp-link "$ROOT/tests/cases/modules_stdlib.pycp")
```

Sanitizer verification is separate from the fast CI (`sanitizers.yml`, or
locally with `-DPYCP_SANITIZE_ADDRESS=ON -DPYCP_SANITIZE_UNDEFINED=ON`).

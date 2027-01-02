# Testing

CMake manages the build and **CTest is the single source of truth for all
tests**. Platform shell scripts (`tests/run.sh`, `tests/run.bat`,
`tests/fixtures/object_centric/run.sh`) are thin wrappers that only call CMake
and CTest; they do not implement separate test logic.

## Configure, build, test

```sh
cmake --preset macos-appleclang            # or linux-gcc / linux-clang / windows-msvc / windows-mingw
cmake --build --preset macos-appleclang --parallel 2
ctest --test-dir build/macos-appleclang -N
ctest --test-dir build/macos-appleclang --output-on-failure --parallel 2
```

`BUILD_TESTING` (standard CMake option, default ON) controls CTest test
registration; `BUILD_TEST` (Pycp-specific option, default OFF) only builds the
legacy internal runtime self-test executables under `src/`, which are also
registered with CTest when present. Disabling `BUILD_TESTING` does not build
those executables.

AOT subproject build parallelism defaults to 1 job per test
(`-DPYCP_AOT_BUILD_JOBS=N` or env `PYCP_AOT_BUILD_JOBS`); each AOT-heavy test
reserves `PYCP_AOT_TEST_PROCESSORS` (default 2) CTest processor slots to keep
`ctest --parallel` resource usage predictable.

`tests/run.bat` honors `PYCP_BUILD_DIR` and `PYCP_CONFIG` (default `build` and
`Release`).

Presets require CMake >= 3.20 (schema version 2); project minimum remains
CMake 3.15, which supports the plain form:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 3
(cd build && ctest --output-on-failure)
```

Visual Studio is a multi-config generator: build with `--config Release` and
run `ctest --test-dir build/windows-msvc -C Release --output-on-failure`.

### Filtering and labels

```sh
ctest --test-dir build -N                  # list all registered tests
ctest --test-dir build -R language         # by name
ctest --test-dir build -L runtime          # by label
ctest --test-dir build -L equivalence_debug
ctest --test-dir build -R vm_aot_consistency
ctest --test-dir build --parallel 2
```

Labels: `language`, `runtime`, `object`, `import`, `aot`, `diagnostics`,
`cpp-api`, `semantic`, `equivalence`, `equivalence_debug`,
`equivalence_release`, `xfail`. Every test has an explicit `TIMEOUT`,
`WORKING_DIRECTORY`, `ENVIRONMENT` (centralized in `cmake/PycpTestEnv.cmake`)
and labels (set in `tests/CMakeLists.txt`).

The `pycp-aot-equiv` and `pycp-aot-equiv-release` convenience targets simply
invoke `ctest -L equivalence_debug` / `equivalence_release`.

## Conventions

- Each comprehensive `.pycp` fixture prints a unique PASS marker; CTest tests
  assert both exit code and marker via `cmake/PycpExpectSuccess.cmake`.
- Error-path tests assert nonzero exit, required substrings and forbidden
  substrings via `cmake/PycpExpectFailure.cmake`.
- Inline negative fixtures are generated into the build tree (never under
  `tests/`, which is guarded by the `equiv_manifest.txt` glob).
- AOT cases (`cmake/PycpAotCase.cmake`) assert generation, CMake configure,
  build, execution and optional generated-source text; they do not compare VM
  and AOT output byte-for-byte.
- C/C++ selftests are CMake executable targets linked to `PycpRuntime`; no
  direct `gcc`/`c++` or `-Wl,-rpath` flags are needed.

## Coverage groups

1. **Language / runtime / object / import**: 36 VM fixtures, preprocessor,
   REPL, bytecode compile+run, dynamic `.cpycp` and bad native entry imports,
   package roles, diagnostics, f-string negative cases, and 6 C/C++ selftests.
2. **Object-centric consistency**: `vm_aot_consistency` compares VM and AOT
   stdout/stderr after CRLF and `0xADDR` normalization
   (`cmake/PycpObjectCentric.cmake`), replacing `sed` / `diff`.
3. **AOT build cases**: 21 generation/configure/build/run cases plus
   diagnostics, source assertions and mode override checks.
4. **AOT equivalence**: each manifest entry is registered per
   `(case, debug/release, shared/static)` and executed by
   `cmake/PycpAotEquivalenceCase.cmake` under CTest scheduling (no internal
   `sh`/`cmd` worker scripts).

## AOT equivalence manifest

`tests/equiv_manifest.txt` is parsed by `cmake/PycpAotEquivalenceCases.cmake`
at configure time; every `.pycp` under `tests/` must be registered or CMake
configure fails. Statuses: `entry`, `xfail`, `xfail-release`, `skip-static`,
`skip`, `helper`. Declared `xfail` tests pass when a difference exists and fail
on XPASS (forcing cleanup of obsolete entries).

## Compiler and platform notes

- Windows MSVC needs `win_flex_bison` for parser generation; the static runtime
  is named `PycpRuntime_static.lib` to avoid colliding with the shared import
  library `PycpRuntime.lib`. Generated AOT projects inherit the active
  generator, compiler and configuration and copy `PycpRuntime.dll` next to the
  exe. The repo preset `windows-msvc` targets Visual Studio 18 2026 (local dev
  machines); GitHub Actions CI uses the hosted-runner generator explicitly
  (`-G "Visual Studio 17 2022"`) with `choco install winflexbison3`
  (bison 3.x, required by `-Wcounterexamples`). Both VS versions are supported;
  use `-C Release` / `-C Debug` with the multi-config generator.
- Windows MinGW-w64 UCRT64 uses `MinGW Makefiles`; Linux/macOS use `Unix Makefiles`.
- POSIX install-env escaping test (`install_env_script_escape`) is registered
  only when `zsh` is found on a non-Windows host, matching the documented POSIX
  shell profile behavior; no silent skipping on Windows.

## Platform responsibilities

GitHub Actions runs Linux x86_64, Windows x86_64 (UCRT64) and Windows x86_64
(MSVC, Release + Debug), including the full AOT equivalence matrix. macOS ARM64
(macOS 15+) is validated locally by the maintainer on Apple Silicon instead of a
queued GitHub Runner; before a release candidate, record the commit SHA,
toolchain versions, clean Release build, `tests/run.sh`,
`tests/fixtures/object_centric/run.sh`, AOT equivalence results and standalone
distribution run on that Mac.

### macOS ARM64 local acceptance

```sh
cd <repo>
git rev-parse HEAD
sw_vers -productVersion; uname -m
export PATH="$(brew --prefix coreutils)/libexec/gnubin:$PATH"
cmake --version; c++ --version; bison --version; flex --version

# 1) Release build (same toolchain overrides as release.yml)
cmake -S . -B build -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release \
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
dist_dir="$(ls -d build/pycp-*)"
codesign --verify --strict "$dist_dir/pycp" "$dist_dir/libPycpRuntime.dylib" \
  "$dist_dir"/stdlib/*.dylib
otool -l "$dist_dir/pycp" | grep -A2 LC_RPATH     # no build-tree absolute rpath
TMP="$(mktemp -d)"; dist_dir="$(ls -d build/pycp-*)"; cp -R "$dist_dir" "$TMP/dist"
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

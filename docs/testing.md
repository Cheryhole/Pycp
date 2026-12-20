# Testing

The main suite is unified:

```sh
bash tests/run.sh
```

Fixtures are under `tests/cases/`. There are no separate per-feature `run.sh`
scripts.

## Conventions

- Each comprehensive `.pycp` fixture prints a unique PASS marker.
- The shell script checks exit codes and those markers; assertions stay minimal.
- Error-path tests check for a nonzero exit and an error-category keyword.
- For small changes, run only the relevant part of `tests/run.sh` by invoking the
  corresponding fixture directly. Full regression is reserved for large changes.

## Groups

1. VM: `language.pycp`, `operators.pycp`, `objects.pycp`, `modules_stdlib.pycp`
   cover the language, operators, object model, TypeHints, modules, argparse,
   and stdlib imports. `time_stdlib.pycp` and `os_timeout.pycp` cover the `time`
   module and `os.run(timeout=)`; `bare_return.pycp` and
   `multiline_callback.pycp` cover the bare `return` and multi-line callback
   lexer fixes. `aot_pkg/main.pycp` covers dotted submodule imports.
   `exceptions.pycp` covers `try` / `catch` / `else`,
   `throw` (including bare re-throw), type unions and the `try?` / `try!` / `try`
   call-site forms. `exception_inheritance.pycp` covers parent-type matching of
   built-in and user-defined exception subclasses, including dotted `inherits`
   paths and chain-preserving re-throw. `loop_value.pycp` covers `loop { }` as an expression
   (`break <value>`); `fstring.pycp` covers f-strings (interpolation order,
   `{{`/`}}`, expression forms, strings inside placeholders, closure capture,
   constant folding) and is also picked up by `pycp-aot-equiv`, which compares
   interpreter and AOT output byte for byte. `numeric_semantics.pycp` covers
   cross-type numeric equality/hashing, exact Integer/Float comparison,
   `OverflowError` on integer arithmetic/shift overflow, and shift precedence;
   `map_view.pycp` covers the live `__map__` view (`keys/values/items/get/has/in`,
   equality, and synchronization); `gc_lifecycle.pycp` covers permanent-object
   stringification and conversion-constructor loops.
2. Preprocessor: `preprocessor.pycp` is run with `pycp -p`; the script checks
   line directives and inline `#lineno` / `#filename`.
3. Diagnostics: `diagnostics_bad.pycp` must fail with a Python-like error;
   `undeclared_assign.pycp` must fail with `NameError` (bare assignment to an
   undeclared name); `exceptions_uncaught.pycp` must exit non-zero with a
   `Traceback (most recent call last):` block, `exceptions_fatal.pycp` must exit
   with status 1 after printing the traceback (`try!`), and
   `exceptions_bad_throw.pycp` must be rejected at compile time (bare `throw`
   outside `catch`).
4. REPL: `repl_input.txt` is piped into `pycp` to exercise interactive mode.
5. C API: `capi.c` is compiled against `build/dist/include` and
   `build/dist/lib` and run as a small C program.
6. GC / ownership: `gc_selftest.cpp` is compiled against the same dist and checks
   permanent-object child marking, trial-deletion cycle collection, external
   references surviving `GC::Collect()`, root counting and `GC::RootHandle`,
   conversion-constructor leak freedom, mpdecimal exception loops, and repeated
   `Initialize`/`Finalize` stability.
6b. Bytecode/parser: `bytecode_selftest.cpp` checks ULEB/SLEB128 boundaries and
   canonical encodings, section boundary / opcode / index / version validation,
   zero/oversized section lengths, trailing data, fixed-seed random malformed
   inputs, NUL-preserving string constant round-trips, and parser state isolation
   after syntax errors at different grammar phases.
7. Package roles: `cases/packages/` verifies library import, program import
   rejection, and `-m` rejection for library packages.
8. AOT: `aot_entry.pycp`, `project/main.pycp`, `aot_exceptions.pycp`,
   `aot_issue_fixes.pycp`, `aot_module_state.pycp`, `aot_pkg/main.pycp` and
   `aot_mode_pkg/` are generated with `pycp -m aot`, built with CMake, and
   executed. The latter ones cover the function-key/closure fixes,
   package-root re-export rewriting, and module-level `obj.attr = v` / `obj[i] = v`
   plus member defaults next to closures (`aot_module_state.pycp`).
   `project/main.pycp` intentionally contains an undeclared assignment and must
   fail with `NameError` in both VM and AOT. `aot_mode_pkg` verifies manifest mode
   declaration and CLI override. AOT tests only require generation, build, and
   run to succeed; they do **not** compare VM/AOT output — except via the two
   equivalence targets below. AOT emits module-call arguments through
   left-to-right temporaries so side effects in argument lists match the VM's
   bytecode order.

   `pycp-aot-equiv` compares every `tests/cases/*.pycp` file against the
   interpreter byte for byte using `--mode=debug` (full tracebacks and
   `NameError` positions). `pycp-aot-equiv-release` keeps the release baseline:
   diagnostic-detail differences are expected and listed as XFAIL.

## Coverage map

| Documentation | Unified fixture |
| --- | --- |
| comments, literals, variables, strings, containers, control flow | `language.pycp` |
| f-strings, `loop { }` values | `fstring.pycp`, `loop_value.pycp` |
| `f[...]` FixedList 字面量 | `fixedlist.pycp` |
| pycp 作用域活视图、eval/exec 的 l/g | `pycp_scope.pycp` |
| operators, precedence, bitwise ops | `operators.pycp` |
| numeric equality/hash, precise Integer/Float/Decimal compare, overflow, shifts | `numeric_semantics.pycp` |
| equality semantics EQ-001~EQ-006 (NaN, custom compare, cyclic containers, hash contract) | `equality_semantics.pycp`, `equality_selftest.cpp` |
| Map numeric keys and `__map__` live view | `map_view.pycp` |
| embedded NUL strings and UTF-8 byte semantics | `string_nul.pycp` |
| strict Integer/Float string parsing | `integer_parse.pycp` |
| VM operand exception safety | `exception_safety.pycp` |
| GC lifecycle / RootHandle / conversion ownership / re-entrancy | `gc_lifecycle.pycp`, `gc_selftest.cpp` |
| VM call argument exception safety (`__call__`, empty/non-empty args) | `exception_safety.pycp` |
| Map view remove/update/replace, nested views, owner lifetime | `map_view.pycp` |
| bytecode validation / LEB128 / parser isolation | `bytecode_selftest.cpp` |
| functions, parameters, classes, decorators, magic methods, type hints | `objects.pycp` |
| modules, stdlib, argparse, typehints | `modules_stdlib.pycp` |
| preprocessor | `preprocessor.pycp` |
| exceptions | `exceptions.pycp`, `aot_exceptions.pycp`, `exception_inheritance.pycp` |
| diagnostics | `diagnostics_bad.pycp`, `undeclared_assign.pycp`,
  `exceptions_uncaught.pycp`, `exceptions_fatal.pycp`, `exceptions_bad_throw.pycp`,
  and the heredoc-written f-string / `break <value>` negative cases in `run.sh` |
| REPL | `repl_input.txt` |
| C API | `capi.c` |
| AOT, package roles | `aot_entry.pycp`, `project/`, `packages/`, `aot_mode_pkg/` |
| AOT release/debug modes | `aot_mode_pkg/`, `pycp-aot-equiv`, `pycp-aot-equiv-release` |
| AOT 模块状态（顶层属性/下标赋值、成员默认值、类 + 闭包） | `aot_module_state.pycp` |

No benchmark suite is retained in the unified tests (see
[performance.md](performance.md) for the standalone benchmark).

## Assertion-based script tests

Script tests use a local `check(cond, name)` helper that throws `RuntimeError`
on mismatch so the process exits non-zero; the final `PASS` marker is only
printed after all checks succeed.

## CI

`.github/workflows/ci.yml` builds Linux Debug and Release configurations, runs
`tests/run.sh`, runs `pycp-aot-equiv` with debug diagnostics, and runs a
separate ASan/UBSan/LSan job.

# Testing

All tests now live in a single unified suite:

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
   call-site forms.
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
6. Package roles: `cases/packages/` verifies library import, program import
   rejection, and `-m` rejection for library packages.
7. AOT: `aot_entry.pycp`, `project/main.pycp`, `aot_exceptions.pycp`,
   `aot_issue_fixes.pycp` and `aot_pkg/main.pycp` are generated with
   `pycp -m aot`, built with CMake, and executed. The latter two cover the
   function-key/closure fixes and package-root re-export rewriting. AOT tests
   only require generation, build, and run to succeed; they do **not** compare
   VM/AOT output.

## Coverage map

| Documentation | Unified fixture |
| --- | --- |
| comments, literals, variables, strings, containers, control flow | `language.pycp` |
| operators, precedence, bitwise ops | `operators.pycp` |
| functions, parameters, classes, decorators, magic methods, type hints | `objects.pycp` |
| modules, stdlib, argparse, typehints | `modules_stdlib.pycp` |
| preprocessor | `preprocessor.pycp` |
| exceptions | `exceptions.pycp`, `aot_exceptions.pycp` |
| diagnostics | `diagnostics_bad.pycp`, `undeclared_assign.pycp`,
  `exceptions_uncaught.pycp`, `exceptions_fatal.pycp`, `exceptions_bad_throw.pycp` |
| REPL | `repl_input.txt` |
| C API | `capi.c` |
| AOT, package roles | `aot_entry.pycp`, `project/`, `packages/` |

No benchmark suite is retained in the unified tests.

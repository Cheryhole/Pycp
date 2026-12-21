# Pycp Documentation

Concise, current reference for the Pycp language, runtime, standard library, and
toolchain. Examples use syntax verified by `tests/run.sh`.

## Language fundamentals

| Topic | Document |
| --- | --- |
| Comments | [comments.md](comments.md) |
| Literals and f-strings | [literals.md](literals.md) |
| Strings | [strings.md](strings.md) |
| Identifiers and keywords | [identifiers-and-keywords.md](identifiers-and-keywords.md) |
| Variables and assignment | [variables-and-assignment.md](variables-and-assignment.md) |
| Containers | [containers.md](containers.md) |
| Control flow | [control-flow.md](control-flow.md) |
| Preprocessor | [preprocessor.md](preprocessor.md) |

## Expressions and declarations

| Topic | Document |
| --- | --- |
| Operators and precedence | [operators.md](operators.md) |
| Type hints | [type-hints.md](type-hints.md) |
| Functions | [functions.md](functions.md) |
| Parameters | [parameters.md](parameters.md) |
| Decorators and visibility | [decorators.md](decorators.md) |
| Classes and inheritance | [classes.md](classes.md) |
| Magic methods | [magic-methods.md](magic-methods.md) |

## Modules and standard library

| Topic | Document |
| --- | --- |
| Modules and packages | [modules.md](modules.md) |
| Standard library overview | [builtins.md](builtins.md) |
| argparse | [argparse.md](argparse.md) |
| Exceptions | [exceptions.md](exceptions.md) |

## Tooling and runtime

| Topic | Document |
| --- | --- |
| AOT compiler | [aot.md](aot.md) |
| REPL | [repl.md](repl.md) |
| Diagnostics | [diagnostics.md](diagnostics.md) |
| C API / ABI | [c-api.md](c-api.md) |
| Testing | [testing.md](testing.md) |
| Architecture | [architecture.md](architecture.md) |
| Coding style / ownership | [coding-style.md](coding-style.md) |
| Historical audits | [audits/README.md](audits/README.md) |
| Performance notes | [performance.md](performance.md) |
| Thread safety | [thread-safety.md](thread-safety.md) |
| Roadmap | [roadmap.md](roadmap.md) |

Feature overview and entry point: [../features.md](../features.md).

## Current constraints

- Pycp is a single-threaded runtime; objects, GC, module imports and the C API must not be shared across threads (see [thread-safety.md](thread-safety.md)).
- Pycp is Python-like, not a Python superset.
- There is no `while` keyword; use `loop if` or `loop { }`.
- Type hints are AST metadata only: no evaluation and no runtime checks.
- `Map` supports `key in m`; it is not iterable in `for ... in`.
- Program packages cannot be imported; library packages cannot be run with `-m`.
- `tests/run.sh` verifies AOT generation, build, and execution; the optional
  `pycp-aot-equiv` target compares interpreter and AOT output.

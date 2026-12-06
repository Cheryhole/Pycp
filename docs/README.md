# Pycp Language Documentation

This directory contains one document per Pycp language feature. Each file describes
the syntax, semantics, and notable quirks of a single feature, verified against the
lexer (`src/parser/PycpLexer.l`), parser (`src/parser/PycpParser.y`), and runtime.

## Feature index

### Language fundamentals

| Feature | Document |
| --- | --- |
| Comments | [comments.md](comments.md) |
| Literals (strings, numbers, None/True/False/ellipsis) | [literals.md](literals.md) |
| Identifiers & keywords | [identifiers-and-keywords.md](identifiers-and-keywords.md) |
| Variables & assignment | [variables-and-assignment.md](variables-and-assignment.md) |
| Strings | [strings.md](strings.md) |
| Containers (List, FixedList, Map) | [containers.md](containers.md) |
| Control flow (if/elif/else, loop, for, match, break/continue) | [control-flow.md](control-flow.md) |
| Exceptions (try/catch/else, throw, try?/try!/try) | [exceptions.md](exceptions.md) |
| Preprocessor directives | [preprocessor.md](preprocessor.md) |

### Expressions & operators

| Feature | Document |
| --- | --- |
| Operators & precedence (arithmetic, comparison, logical, `in`, `not`, `of`, shifts, `|` / `^` / `&`) | [operators.md](operators.md) |
| Type hints (`A | B`, `None`, `typehints`, AST-only metadata) | [type-hints.md](type-hints.md) |

### Declarations & object model

| Feature | Document |
| --- | --- |
| Functions & closures | [functions.md](functions.md) |
| Parameters (*args, **kwargs, defaults, keyword-only) | [parameters.md](parameters.md) |
| Decorators & visibility | [decorators.md](decorators.md) |
| Classes & inheritance | [classes.md](classes.md) |
| Magic methods | [magic-methods.md](magic-methods.md) |

### Modules & standard library

| Feature | Document |
| --- | --- |
| Modules & packages (import, from, package.mpycp, roles) | [modules.md](modules.md) |
| Standard library overview | [builtins.md](builtins.md) |
| argparse | [argparse.md](argparse.md) |

### Tooling & runtime

| Feature | Document |
| --- | --- |
| AOT compiler | [aot.md](aot.md) |
| REPL | [repl.md](repl.md) |
| Diagnostics | [diagnostics.md](diagnostics.md) |
| C API / ABI | [c-api.md](c-api.md) |
| Testing | [testing.md](testing.md) |
| Performance | [performance.md](performance.md) |
| Changelog (user-visible changes) | [../CHANGELOG.md](../CHANGELOG.md) |

## Quick orientation

Pycp is a Python-like language implemented in C++17. It does **not** aim to be a
Python superset: several Python constructs are intentionally absent. The most
important differences for readers of these docs:

- Logical operators are the keywords `and` / `or` (short-circuit, Python semantics);
  there is no `&&` / `||`. `not` / `!` is a unary operator. Precedence:
  `or` < `and` < `not` < comparison.
- No augmented assignment (`+=`, `++`), no `while` (use `loop if`, or `loop { }` +
  `break`), and no ternary expression. Comparison chaining is supported. Type hints
  are accepted as comment-only AST metadata; see [type-hints.md](type-hints.md).
  `continue` is available and affects only the innermost loop.
- Statements are separated by **newlines**; parentheses `() [] {}` allow implicit
  line continuation inside them.
- `self` and `this` are **not** keywords: `self` is just the conventional first
  parameter name of a method, and `this` is the module function `moduletools.this`.
- Exceptions use `try` / `catch` / `else` plus `throw`; there is **no `finally`**
  (write `catch { cleanup(); throw }`). See [exceptions.md](exceptions.md).

## Error messages (diagnostics)

Errors are reported in a Python-like form: the location line, the offending source
line indented by four spaces, a `^` caret line, then the error text.

```
File "demo.pycp", line 2
    x = 1 y = 2
    ^
SyntaxError: invalid syntax
```

This applies to lexer / preprocessor / parser errors as well as runtime exceptions
(`TypeError`, `NameError`, `MatchError`, …). The caret points at the first
non-whitespace character of the line; tabs count as four display columns.

When the source text is unavailable — AOT-compiled programs run as a separate
process, `.cpycp` bytecode input, or a native-extension path — the output falls
back to the two-line form (location line + error text). A missing entry file is a
single, explicit line:

```
FileNotFoundError: No such file or directory: './missing.pycp'
```

## AOT: AST-structured generator

`pycp -m aot` parses each source module to an AST and emits structured C++:
functions use `Extension::CompileArgs` wrappers, literals live in a per-module
constant pool, module access uses `GetAttr` + `Pycp::Call`, closures use
`FrameContext`, and classes reuse the runtime `Class` / `Instance` /
`BoundMethod` objects.

The generated project contains `__pycp_main.gen.cpp`, one `<module>.gen.cpp`
per dependency, a module registration stub (to pull static archives in and
register them), and a `CMakeLists.txt`. Link modes are controlled with
`--compile-runtime=shared|static` and `--compile-modules=shared|static`.

**Validation**: the unified suite (`tests/run.sh`) only requires AOT generation,
CMake build, and execution to succeed. It does not compare VM and AOT output
byte-for-byte. A single-module case covers classes, TypeHints, match, and loops;
a multi-module project covers imports and function calls.

Known limitation: `loop { break value }` expression values are not lowered
correctly by the current generator. This is documented here but is not treated
as a suite failure under the runnable-only AOT policy.

## C API (`PycpCApi.h`)

`src/abi/PycpCApi.h` is a C-compatible API for FFI and generated code. Unlike the
older `PYCP_*` symbols (27 bare forwarding functions with no callers), every
fallible operation returns `Pycp_Result { value, code, error }`:

- C++ exceptions are caught at the C boundary and converted to `PycpStatus` plus
  fixed-size error fields — they never cross `extern "C"` (UB for C callers).
- `value` is **owned** (call `PycpCAPI_Discard` or `PycpCAPI_Decref`); arguments
  are **borrowed**.
- `PycpCapi.hpp` wraps results into RAII `Pycp::Capi::Handle` and rethrows the
  matching Pycp exception for generated code.

```c
Pycp_Result r = PycpCAPI_Integer(7);
if (PycpCAPI_IsOk(&r)) {
    Pycp_Result sum = PycpCAPI_Add(r.value, other);
    PycpCAPI_Discard(&sum);
}
PycpCAPI_Discard(&r);
```

The old `PYCP_*` symbols remain link-compatible but now also guard against
exception leakage (they return `nullptr`/`0` on failure).

## Object-model performance

Hot paths were optimised in `src/abi/PycpABI.cpp`:

- `Integer::FromLong` now hits an enlarged small-integer pool `[0, 256]`;
- exact-`Integer` operands take an inline fast path in `Add` / `Sub` / `Mul` /
  `Div` (no virtual dispatch, no Float/Decimal probing).

Historical measurements (see [performance.md](performance.md)): recursion
**1.32×**, integer-heavy **1.08×**, other benchmarks neutral. The benchmark
harness is no longer part of the unified test suite.

Generated code uses the CAPI-backed `Pycp::Call` / `GetAttr` / operator helpers,
a per-module constant pool, `Pycp::OwnedScope` for locals and `FrameContext` for
closures. Modules are translated to independent `.gen.cpp` units; a generated
registration stub pulls static archives in and registers them with
`Pycp::RegisterAotModule`, so `ImportModule` works without `--whole-archive`.

See each feature document for details.

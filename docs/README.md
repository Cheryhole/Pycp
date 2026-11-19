# Pycp Language Documentation

This directory contains one document per Pycp language feature. Each file describes
the syntax, semantics, and notable quirks of a single feature, verified against the
lexer (`src/parser/PycpLexer.l`), parser (`src/parser/PycpParser.y`), and runtime.

## Feature index

| Feature | Document |
| --- | --- |
| Comments | [comments.md](comments.md) |
| Literals (strings, numbers, None/True/False) | [literals.md](literals.md) |
| Identifiers & keywords | [identifiers-and-keywords.md](identifiers-and-keywords.md) |
| Variables & assignment | [variables-and-assignment.md](variables-and-assignment.md) |
| Operators & precedence | [operators.md](operators.md) |
| Control flow (if/elif/else, loop, for, match, break, continue) | [control-flow.md](control-flow.md) |
| Functions (def, anonymous, closures) | [functions.md](functions.md) |
| Parameters (*args, **kwargs, defaults, keyword-only) | [parameters.md](parameters.md) |
| Decorators & visibility (@private/@public/@readonly) | [decorators.md](decorators.md) |
| Classes & inheritance | [classes.md](classes.md) |
| Magic methods (operator/operator overloading) | [magic-methods.md](magic-methods.md) |
| Containers (List, FixedList, Map) | [containers.md](containers.md) |
| Modules & packages (import, from, package.mpycp) | [modules.md](modules.md) |
| Preprocessor (# directives) | [preprocessor.md](preprocessor.md) |
| Standard library (no built-in functions/objects) | [builtins.md](builtins.md) |

## Quick orientation

Pycp is a Python-like language implemented in C++17. It does **not** aim to be a
Python superset: several Python constructs are intentionally absent. The most
important differences for readers of these docs:

- Logical operators are the keywords `and` / `or` (short-circuit, Python semantics);
  there is no `&&` / `||`. `not` / `!` is a unary operator. Precedence:
  `or` < `and` < `not` < comparison.
- No augmented assignment (`+=`, `++`), no `while` (use `loop if`, or `loop { }` +
  `break`), no ternary expression, no comparison chaining, no type hints.
  `continue` is available and affects only the innermost loop.
- Statements are separated by **newlines**; parentheses `() [] {}` allow implicit
  line continuation inside them.
- `self` and `this` are **not** keywords: `self` is just the conventional first
  parameter name of a method, and `this` is the module function `moduletools.this`.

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

## AOT preview: structured fast path

`aot-preview` is an **experimental sibling** of the `aot` module folder. It is an
intact copy of all six `.pycp` files; `src/stdlib/aot/` is deliberately left
untouched, so `pycp -m aot` keeps its exact behaviour and byte-for-byte identical
generated C++. The preview is opt-in and must be invoked explicitly:

```
pycp -m aot-preview hello.pycp hello_build
pycp -m aot-preview hello.pycp hello_build --preview-structured=off
pycp -m aot-preview hello.pycp hello_build --show-structured
```

For code objects that pass a conservative whitelist, the generated function body
uses named C++ locals, the `Pycp::Owned` handle operators, and a fixed-capacity
stack-allocated operand stack instead of a `BC::Environment` frame and a
`std::vector` operand stack. Everything else falls back to the original
stack-machine body. The function ABI (`pycp_fn_N(self, argv, argc)` wrapped by
`BytecodeFunction::invoke`) is unchanged, so closures, methods, parameter shapes
and default values keep working.

**Whitelist** (all must hold; otherwise the original body is emitted):

1. Every `free_names` entry is a *pure global* — it must not appear in the local
   names of any code object in the module (otherwise it is a real capture). Note
   that `free_names` also contains ordinary globals such as imported module names
   and globally defined functions.
2. Every opcode is in the verified allowlist (`MAKE_FUNCTION`, `MAKE_CLASS`,
   `MARK_BINDING`, `CALL_KW` are excluded).
3. Every `STORE_VAR` target is a local (no global writes). In practice this means
   the module top-level object falls back, because `import` stores the module name
   into the global namespace; **function bodies are the optimisation target**.
4. Global reads go through the module namespace, never through a frame.

`--show-structured` reports whether the fast path is on; generated `.gen.cpp`
files tag each function with either `// [aot-preview: structured]` or
`// [aot-preview: fallback] <reason>`, so coverage is directly observable.
`--preview-structured=off` keeps the same behaviour as `aot` (byte-identical
output is no longer promised because generated files now include the shared
support header).

**Semantics**: the fast path is still a one-to-one translation of the bytecode,
so evaluation order stays left-to-right (C++17 leaves binary operands and call
arguments unspecified). Operators are fully parenthesised. Comparison results
remain Pycp objects, so conditions go through `Pycp::is_true`; `and`/`or` keep
their short-circuit-and-return-operand semantics. Dynamic dispatch is not
devirtualised.

**Performance**: removes the per-call `shared_ptr<Environment>`, local-name table,
name lookups, `std::vector` operand stack and its heap allocation. Reference
counting, virtual dispatch and `BytecodeFunction::invoke` binding remain. Expect
roughly 1.3–2× on code dominated by simple function calls, not an order of
magnitude.

**Validation**: `tests/aot_structured/` compares VM interpretation, `aot` output
and `aot-preview` output byte-for-byte (stdout, stderr, exit code), including
evaluation order, precedence, truthiness, short-circuiting, recursion, closure
fallback and diagnostics.

Because this is a complete copy, bug fixes must be applied to both folders until
the experiment converges back into `aot`.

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

Measured with `bash tests/object_model_bench/run.sh compare` (see
[performance.md](performance.md)): recursion **1.32×**, integer-heavy **1.08×**,
other benchmarks neutral. `aot-preview` generated code uses the CAPI for binary
and comparison operators, unary `not` and attribute reads; its fast-path
functions are tagged `// [aot-preview: structured]` and fallback functions
`// [aot-preview: fallback] <reason>`.

### Example-style output

`aot-preview` can emit code shaped like `.ignored/walk.cpp` for proven-simple
functions (those containing a `for` loop and only module-attribute calls). Shared
helpers live in `abi/PycpAotSupport.hpp`; each standard library module has its
own `Pycp::Object`-derived view header under `stdlib/`, published into
`dist/include/stdlib/`:

```cpp
#include "abi/PycpAotSupport.hpp"
#include "stdlib/os_view.hpp"
#include "stdlib/io_view.hpp"

PYCP_IMPORT(os);
static os_view* os = nullptr;

static Pycp::Object* walk(Pycp::Object* path) {
    Pycp::Object* fpath = nullptr;
    for (Pycp::Object* f : PycpIterable(os->listdir(path))) {
        fpath = os->join(path, f);
        PYCP_IF(os->is_dir(fpath)) {
            walk(fpath);
        }
        PYCP_ELSE {
            // ...
        }
    }
    return Pycp::None::instance;
}

// [aot-preview: kwargs]
static Pycp::Object* pycp_fn_1(Pycp::Object* function_object,
                               Pycp::Object* receiver,
                               Pycp::FixedList* args,
                               Pycp::Map* kwargs) {
    PycpNativeBindResult bind;
    if (pycp_has_kwargs(function_object)) {
        if (!pycp_bind_native_args_kwargs(function_object, receiver, args, kwargs, bind)) {
            throw Pycp::TypeError(bind.error);
        }
    }
    return walk(bind.argv[0]);
}
```

Module views are created once in `pycp_fn_0`, stored in global pointers and
registered as GC roots; they are released in `pycp_fini_consts()`. A view is a
C++ proxy, not the real `Module`: it holds the module object and is allocated as
a `Pycp::Object` subclass. All ten builtin stdlib modules have complete views
under `src/abi/stdlib/`: `ast_view`, `bytecode_view`, `classtools_view`,
`io_view`, `json_view`, `maths_view`, `moduletools_view`, `os_view`,
`pycp_view` and `sstream_view`. Each view enumerates the module's public
functions as C++ methods, types as callable constructors plus `*_type()`
accessors, and constants/variables as attribute accessors. Functions registered
in `Pycp::RegisterModuleNativeFunctions` are called directly through the module
native registry; unregistered functions and all types/constants fall back to or
read from the real `Module` via CAPI. No view pretends to be a real `Module`, and
symbols not exported by a module are not synthesised.

Generated variable names follow the script: module view globals use the import
binding (`os`, or `sys` for `import os as sys`), convenience-function parameters
use the script parameter names, and no `p0`/`path = p0` copies are emitted.
Constants remain in the compiled constant pool.

`PYCP_IF(expr)`, `PYCP_ELIF(expr)` and `PYCP_ELSE` perform `Pycp::is_true` inside
the macro, so generated conditionals contain no explicit truth conversion.
Generated call sites use the same shape as pycp source: calls to simple
same-module functions are emitted as direct C++ calls such as `walk(fpath)`, with
forward declarations when needed. Simple functions keep natural signatures;
functions with defaults, keyword-only parameters, `*args`, `**kwargs` or method
`self` use the extension-style container signature and perform binding inside
the function through `Extension::ArgTable::TryBind` and `ArgResult`. Functions
with `**kwargs` are marked with `// [aot-preview: kwargs]`, expose
`has_kwargs()` on the function object and use a dedicated binding branch.

Known builtin modules reuse the real `Module*` held by their view/`ModuleRef`;
their top-level `LOAD_MODULE` no longer calls `ImportModule` again. User modules
still use `ImportModule`. Complex functions (closures, classes, `CALL_KW`,
`match`) retain the stack-machine fallback; duplicated tail
`pycp_release_frame(env); return ...;` is removed. Old `aot` output keeps the
legacy `(self, argv, argc)` ABI through a compatibility constructor.

`tests/aot_structured/run.sh` asserts the split: generated files include the
shared and per-module headers, emit `PYCP_IMPORT(os)`, `static os_view* os`, `os->listdir`,
`for (`, `PYCP_IF` and `walk(fpath)` with no `goto L_`, `t0_iter` or redundant
`Pycp::Object* f` declaration in the structured body. It also checks that the
generic module-view methods are absent from `PycpAotSupport.hpp`.

See each feature document for details.

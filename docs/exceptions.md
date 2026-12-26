# Exceptions

Pycp has `try` / `catch` / `else` blocks, a `throw` statement, and three
call-site forms (`try`, `try?`, `try!`). There is **no `finally`**: a cleanup that
must run in both paths is written as `catch { cleanup(); throw }`.

```pycp
import io
import pycp

func load(path: String) -> String {
    throw pycp.exceptions.FileNotFoundError("missing: " + path)
}

try {
    io.print(load("data.txt"))
} catch FileNotFoundError as e {
    io.print("missing", e.message)
} catch (ValueError | IndexError) as e {
    io.print("bad data", e.type)
} catch {
    io.print("unknown")
} else {
    io.print("loaded")      // only when the try body finished normally
}
```

## `try` / `catch` / `else`

- The `try` body runs first. Any exception raised in it is matched against the
  `catch` clauses **in source order**; the first match wins.
- `else` runs **only when the try body finished without an exception**. An exception
  raised inside `else` is *not* caught by the sibling `catch` clauses — it propagates
  to the enclosing `try` (same rule as Python).
- At least one `catch` clause is required (`try { } else { }` alone is a syntax
  error), because there is no `finally`.
- `}` may be followed by `catch` / `else` on the next line; like `elif` / `else`,
  blank lines and comments in between are ignored.

## Matching a clause

| Form | Meaning |
| --- | --- |
| `catch ValueError { }` | match one type, no binding |
| `catch ValueError as e { }` | match one type, bind the exception object |
| `catch (ValueError | IndexError) as e { }` | match any listed type |
| `catch { }` | bare catch: match everything, must be the **last** clause |

- Matching uses the exception's **Class identity and inheritance chain**: a
  parent type catches its descendants, so `catch ValueError` also catches
  `MyError inherits ValueError`.
- Dotted paths of any length are preserved (e.g. `catch pycp.exceptions.ValueError`)
  and strictly matched by defining module + `Class` identity / inheritance chain;
  a dotted path that cannot be resolved **never** falls back to matching its last
  segment. Single-segment names match by `type_chain` name (including native C++
  exceptions and `pycp.exceptions` built-ins).
- `catch Exception` is the root catch and matches every Pycp exception.
- A typed clause placed after a bare `catch` is unreachable, so it is rejected at
  parse time: `bare catch must be the last clause`.

## The bound exception object

`catch ... as e` binds a snapshot of the exception, available for the rest of the
enclosing function (declaration semantics, function-scoped):

| Member | Meaning |
| --- | --- |
| `e.type` | type name, e.g. `"ValueError"` |
| `e.message` | message text without the `"Type: "` prefix |
| `e.file` | source file of the raise site (may be empty) |
| `e.line` | line number of the raise site (`-1` when unknown) |

`io.print(e)` prints the message; `repr`-style output is `ValueError('msg')`.

### Actual type identity

Catching a parent type does not change the exception's actual type:

```pycp
try {
    throw ValueError("bad")
} catch Exception as e {
    io.print(pycp.typeof(e))   // <class "ValueError">
    io.print(e.__class__)      // <class "ValueError">
}
```

`pycp.typeof(e)` and `e.__class__` return the real exception class, including
user-defined exceptions and same-named classes from different modules. The
runtime's internal unified exception wrapper is not exposed to scripts.

## `throw`

```pycp
throw pycp.exceptions.ValueError("bad input")   // instance: raised as ValueError
throw pycp.exceptions.ValueError                // callable: instantiated with no arguments
throw                                // bare: re-raise the exception being handled
```

- A bare `throw` is only valid inside a `catch` body; anywhere else it is a
  **compile-time error** (`bare 'throw' is only allowed inside a 'catch' block.`).
- Throwing something that is neither an exception instance nor callable raises
  `TypeError: exceptions must derive from Exception`.
- Built-in errors are ordinary exceptions: a `KeyError` raised by `Map` lookup, a
  `ValueError` raised by arithmetic, or a `NameError` from an undeclared name can
  all be caught by name.

### Available exception names

All built-in exception constructors live in the **`pycp.exceptions`** submodule
(they are *not* available directly on `pycp`; `pycp.ValueError` raises
`AttributeError`):

`Exception`, `TypeError`, `ValueError`, `OverflowError`, `NameError`, `IndexError`,
`KeyError`, `AttributeError`, `RuntimeError`, `ImportError`, `IOError`,
`FileNotFoundError`, `MatchError`, `VMError`, `StopIteration`, `BytecodeError`,
`NativeExtensionError`, `TimeoutError`.

`OverflowError` is raised by 64-bit `Integer` arithmetic (`+ - *`, unary `-`,
`//`, `**`, `<<`) when the exact result does not fit in `int64_t` (for example
`9223372036854775807 + 1` or `1 << 63`).

Each takes an optional `message` (`pycp.exceptions.ValueError()` is valid). `catch`
accepts any of these names, plus any name you throw yourself — matching never
resolves the name at run time, so a typo simply never matches.

Three equivalent ways to reach them:

```pycp
import pycp
pycp.exceptions.ValueError("a")            // attribute access

import pycp.exceptions                     // binds the root name `pycp`
pycp.exceptions.ValueError("b")

from pycp.exceptions import ValueError     // binds `ValueError` directly
throw ValueError("c")
```

Built-in exception names are type classes: they can be called to construct an
exception and can also be used as an `inherits` parent.

> `for` loops consume `StopIteration` internally; `catch StopIteration` therefore
> only sees exceptions you throw explicitly.

## Exception inheritance

Built-in exceptions form this hierarchy:

- `FileNotFoundError` and `TimeoutError` → `IOError` → `Exception`
- `ValueError`, `TypeError`, `NameError`, `IndexError`, `KeyError`,
  `AttributeError`, `RuntimeError`, `ImportError`, `StopIteration`,
  `MatchError`, `OverflowError`, `BytecodeError`, `VMError`,
  `NativeExtensionError` → `Exception`

User-defined exception classes inherit with the same `inherits` keyword as
ordinary classes. Both a bound name and a dotted path work as the parent:

```pycp
from pycp.exceptions import ValueError

class MyError inherits ValueError {
    func __initialize__(self, message: String) {
        self.message = message
    }
}

class DottedError inherits pycp.exceptions.ValueError { /* ... */ }

try {
    throw MyError("bad")
} catch ValueError as e {
    io.print(e.type, e.message)   // MyError bad
}
```

`e.type` is always the actual thrown type (`MyError`), while matching uses the
full chain (`MyError` → `ValueError` → `Exception`). The `message` field is
preferred for user exception instances; otherwise `__string__()` is used when
the class overrides it. A bare `throw` inside a `catch` preserves the full chain
so an outer parent clause can still match.

## Call-site forms

| Form | Behaviour |
| --- | --- |
| `try expr` | transparent marker: evaluates `expr`, zero runtime cost |
| `try? expr` | swallows **any** exception, the expression evaluates to `None` |
| `try! expr` | on exception prints the traceback and exits with status 1 |

```pycp
let ok = try? io.read("maybe.txt")   // None on failure
let forced = try! config.load()      // aborts the process on failure
let plain = try io.read("a.txt")     // identical to io.read("a.txt")
```

The operand is a **postfix chain**: an identifier, a parenthesised expression, or
a container literal followed by `.attr`, `[index]` and `(args)`. `try {` always
starts a `try` block; a Map literal can be used directly:

```pycp
risky(try #{ "k": 1 })
```

`try?` / `try!` bind tighter than binary operators: `try? f() + 1` parses as
`(try? f()) + 1`.

`try!` output cannot be intercepted by an enclosing `catch`: it terminates the
process immediately.

## Uncaught exceptions

An exception that reaches the top prints a Python-style traceback (outermost frame
first) followed by `<Type>: <message>`:

```
Traceback (most recent call last):
  File "app.pycp", line 12, in <module>
  File "app.pycp", line 8, in outer
  File "app.pycp", line 4, in inner
ValueError: deep
```

- **VM (interpreted)**: every frame is reported with its call site line.
- **AOT (compiled)**: frames are recorded per function without line numbers
  (`File "app.pycp", in inner`); if no frame information is available the previous
  single-location block (`File "... ", line N` + source line + `^` + message) is
  printed instead.

## Not supported

- `finally` blocks — use `catch { cleanup(); throw }` (and `else` for the
  no-exception path).
- `except (A, B)` tuples — use `catch (A | B)` unions instead.
- `raise ... from ...` / re-throwing a different exception with an explicit cause.

See [control-flow.md](control-flow.md) for `match`, and
[identifiers-and-keywords.md](identifiers-and-keywords.md) — `try`, `catch` and
`throw` are reserved keywords.

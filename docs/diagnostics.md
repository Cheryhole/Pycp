# Diagnostics

Pycp reports errors in a Python-like form when source text is available:

```text
File "demo.pycp", line 2
    x = 1 y = 2
    ^
SyntaxError: invalid syntax
```

The caret points at the first offending non-whitespace character; tabs count as
four display columns. The same format is used for lexer, preprocessor, parser,
and runtime exceptions such as `TypeError`, `NameError`, and `MatchError`.

## Fallback form

When source text is unavailable — `.cpycp` bytecode without source, or some
native-extension paths — output falls back to a two-line form: location plus
error text. A missing entry file is reported as:

```text
FileNotFoundError: No such file or directory: './missing.pycp'
```

## AOT diagnostics modes

AOT defaults to `release`: generated programs still fail on the same errors with
the same error type, short message, and exit status, but tracebacks omit file and
line numbers. `--mode=debug` (or a `package.mpycp` declaration) emits the full
Python-style traceback with `File "<path>", line <N>, in <func>`, including
`NameError` from undeclared assignments. See
[aot.md](aot.md#diagnostics-modes) for the mode switch and precedence rules.

## Common diagnostics

- `SyntaxError: invalid syntax` — parser rejected a statement or expression.
- `NameError: name 'x' is not defined` — unresolved variable/module name.
- `TypeError` — operator or call received an unsupported operand type.
- `ImportError` — missing module, or a package-role conflict.
- `MatchError` — no `match` branch matched.
- `ValueError` — invalid value for an otherwise well-typed operation.

Preprocessor directives can emit `error`, `warning`, or `message` through
`# send`; see [preprocessor.md](preprocessor.md).

## f-string diagnostics

f-strings are checked at compile time (lexer, plus one parser rule for block
expressions), so each of these aborts compilation before any code runs:

| Situation | Message |
| --- | --- |
| `{` without a closing `}` | `SyntaxError: unterminated f-string interpolation.` |
| `{}` / `{  }` | `SyntaxError: empty expression in f-string interpolation.` |
| `loop { }` / `match` inside `{...}` | `SyntaxError: block expressions (loop/match) are not allowed in f-string interpolation; compute the value into a variable first.` |
| `{x!s}` / `{x!r}` | `SyntaxError: conversion specifiers (!s / !r) are not supported in f-strings.` |
| `{x:spec}` | `SyntaxError: format specifiers are not supported in f-strings yet.` |
| literal spans two lines | `SyntaxError: f-string literals must be single-line.` |
| `f"...{f"..."}..."` | `SyntaxError: nested f-strings are not supported.` |
| lone `}` | `SyntaxError: single '}' in f-string; use '}}' for a literal brace.` |

A prefix `!` that is *not* followed by `s`/`r` (plus `}` or `:`) stays the ordinary
logical-not operator, so `f"{!flag}"` is valid. At run time the only f-string
specific error is a `TypeError` from a `__string__()` that does not return a
`String`.

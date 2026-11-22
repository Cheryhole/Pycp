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

When source text is unavailable — AOT-compiled binaries, `.cpycp` bytecode
without source, or some native-extension paths — output falls back to a two-line
form: location plus error text. A missing entry file is reported as:

```text
FileNotFoundError: No such file or directory: './missing.pycp'
```

## Common diagnostics

- `SyntaxError: invalid syntax` — parser rejected a statement or expression.
- `NameError: name 'x' is not defined` — unresolved variable/module name.
- `TypeError` — operator or call received an unsupported operand type.
- `ImportError` — missing module, or a package-role conflict.
- `MatchError` — no `match` branch matched.
- `ValueError` — invalid value for an otherwise well-typed operation.

Preprocessor directives can emit `error`, `warning`, or `message` through
`# send`; see [preprocessor.md](preprocessor.md).

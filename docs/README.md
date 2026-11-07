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

See each feature document for details.

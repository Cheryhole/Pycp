# Literals

Literals produce constant values of the built-in types.

## Strings (double-quoted only)

Strings are delimited by double quotes. Single-quoted strings are **not** supported.

```pycp
let greeting = "hello"
let path = "C:/temp/out.txt"
```

### Escape sequences

| Escape | Meaning |
| --- | --- |
| `\n` | newline |
| `\t` | tab |
| `\r` | carriage return |
| `\0` | null byte |
| `\\` | backslash |
| `\"` | double quote |
| `\'` | single quote |
| `\a` | bell |
| `\b` | backspace |
| `\f` | form feed |
| `\v` | vertical tab |
| `\xHH` | byte with two-digit hex value `HH` |
| `\uXXXX` | Unicode code point `XXXX` (emitted as UTF-8 bytes) |

Unknown escape sequences are kept verbatim (backslash + character) without error.
Strings are byte strings: `\0` / `\x00` produce an embedded NUL byte that is
preserved by length/index/slice/search and bytecode serialization (see
[strings.md](strings.md)); `\uXXXX` only emits the UTF-8 encoding, it does not
make indexes count code points.

### f-strings (interpolated strings)

An `f` (or `F`) immediately before the opening quote makes the literal an
**f-string**: an expression of type `String` whose `{...}` placeholders are
evaluated at run time.

```pycp
let name = "world"
let age = 42
io.print(f"hi {name}, age {age}")     // hi world, age 42
io.print(f"{1 + 2 * 3}")             // 7
io.print(f"open {{ brace")           // open { brace
```

Semantics:

- Placeholders are evaluated **once each, left to right**; every value is
  converted with `__string__()` (via `sstream.StringStream`, which is what the
  literal is lowered to), so a `__string__()` that returns a non-`String` raises
  `TypeError`.
- `{{` and `}}` produce literal braces; a lone `}` is an error.
- `f""` and f-strings without placeholders are folded into ordinary string
  constants at compile time.
- The literal is an expression, so it can be passed, indexed, compared, etc.

Within a placeholder the **full expression grammar** is available (calls,
attribute/index chains, operators, single-line list / #[...] FixedList / #{...} Map literals, `try?` /
`try!`, prefix `!`). Two escaping rules apply because the placeholder lives
inside the f-string:

```pycp
let table = #{"k": 7}
io.print(f"{table['k']}")          // single quotes are allowed inside a "..." f-string
io.print(f"{table[\"k\"]}")        // escaped double quotes still work
io.print(f"{\"quoted\" + \"!\"}")   // quoted!
```

Not supported in this version (all are compile-time `SyntaxError`s):

| Feature | Diagnostic |
| --- | --- |
| `{expr!s}` / `{expr!r}` | `conversion specifiers (!s / !r) are not supported in f-strings.` |
| `{expr:spec}` | `format specifiers are not supported in f-strings yet.` |
| `loop` / `match` inside `{...}` | `block expressions (loop/match) are not allowed in f-string interpolation; ...` |
| nested `f"..."` | `nested f-strings are not supported.` |
| spanning lines | `f-string literals must be single-line.` |
| `{` without `}` | `unterminated f-string interpolation.` |
| `{}` | `empty expression in f-string interpolation.` |
| lone `}` | `single '}' in f-string; use '}}' for a literal brace.` |

## Numbers

| Form | Example | Type |
| --- | --- | --- |
| Integer | `42` | `Integer` |
| Hexadecimal | `0xFF` | `Integer` (decimal value) |
| Float | `3.14` | `Float` |
| Float suffix | `3.14f` / `2f` | `Float` |
| Decimal suffix | `0.10d` / `2d` | `Decimal` (exact) |

- A decimal literal **without** a suffix is a `Float`, not a `Decimal`. To get exact
  decimals, always use the `d` / `D` suffix.
- Hexadecimal literals out of range are a lexer error.
- `Decimal` is constructed from the exact source text (e.g. `0.10d` keeps two decimal
  places), unlike `Float` which uses binary floating point.

## Boolean & None literals

`True` and `False` are boolean literals (type `Boolean`, a subtype of `Integer`).
`None` is the null literal. These are keywords, not identifiers.

```pycp
let flag = True
let empty = None
```

## Container literals

List, FixedList, and Map literals are described in
[containers.md](containers.md) because they involve type-level behavior rather than
pure syntax.

### FixedList literal (`#[...]`) and Map literal (`#{...}`)

`#[` immediately before `]`-terminated elements creates an immutable `FixedList`;
`#{` creates a `Map`. Plain `{...}` is always a code block:

```pycp
let pair = #[1, 2]        // FixedList, not List
let empty = #[]           // empty FixedList
let nested = #[[1, 2], #[3]]
let map = #{"name": "Pycp"}
let empty_map = #{}
```

Elements are ordinary expressions evaluated left to right; `#[...]` is the
`FixedList` counterpart of `[...]`. There is no spread (`*seq`) and no `{expr}`
interpolation — write the expressions directly.

`#` is not an identifier, so `f`, `fixed`, `map` remain ordinary variables and
`f[0]` / `fixed[0]` / `map["name"]` are normal indexing expressions.

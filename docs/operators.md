# Operators & Precedence

Pycp has arithmetic, comparison, logical, membership, shift and bitwise operators.
There is no modulo operator.

## Arithmetic

| Operator | Meaning | Example |
| --- | --- | --- |
| `+` | addition | `a + b` |
| `-` | subtraction | `a - b` |
| `*` | multiplication | `a * b` |
| `/` | division | `a / b` |
| `**` | power (right-associative) | `a ** b` |
| unary `-` | negation | `-a` |

Behavior is defined by the operands' magic methods; see
[magic-methods.md](magic-methods.md). For built-in numbers, `/` is true division.

```pycp
let area = 3.14 * r ** 2
let neg = -x
```

## Comparison

| Operator | Meaning |
| --- | --- |
| `==` | equal |
| `!=` | not equal |
| `<` | less than |
| `<=` | less than or equal |
| `>` | greater than |
| `>=` | greater than or equal |

```pycp
if a == b {
    // ...
}
```

### Return types (Pycp-specific)

- All comparison operators return a `Boolean`, matching Python.
- `Integer`/`Boolean` and `Float` compare **exactly** (an `Integer` is never
  rounded to `double`), so `9007199254740993 > 9007199254740992.0`.
- `Decimal` vs `Float` compares by converting the `Float` through a 17-significant-digit
  decimal representation (guaranteed round-trip for `double`, but **not** the shortest
  such representation; e.g.
  `Decimal("0.10000000000000001") == 0.1` is true, `Decimal("0.1") == 0.1` is
  false); NaN comparisons are unordered (`==` false, `!=` true, ordering false),
  and `±Infinity`/`±0.0` follow numeric order.
- Equal numeric values share a hash across `Boolean`/`Integer`/`Float`/`Decimal`
  and therefore address the same `Map` key.

### Equality contract (EQ-001–EQ-006)

- Built-in numeric types, `String`, `List`, `FixedList`, `Map` and `Range` use
  **value equality**; ordinary user instances use **identity equality** unless
  the class defines `__equal__` / `__not_equal__`.
- NaN follows numeric semantics before identity short-circuiting: NaN is never
  equal to any value (including itself), `!=` is always `True`, and all ordered
  comparisons return `False`. This applies to `Float`, `Decimal` and mixed
  comparisons.
- Container comparisons recurse through the same `Compare` entry used by `==`.
  Self-referential and cyclic containers are protected by an active-pair guard
  (co-inductive equality), so `a == b` on distinct cyclic structures terminates.
  `in`, `index`, `count` and `remove` use the same equality protocol.
- Custom comparison methods may return any object: the runtime interprets it
  with Pycp truthiness and converts the result to `Boolean`. If a class defines
  only one of `__equal__` / `__not_equal__`, the other is derived by negation.
  With two custom instances, the left operand's protocol is used when defined;
  otherwise the right operand's protocol is used. If both sides define a
  protocol and disagree, the left side wins — symmetry is the user's
  responsibility (see [magic-methods.md](magic-methods.md)).
- Value-equal objects must have equal hashes (`a == b ⇒ hash(a) == hash(b)`).
  For user classes with value equality, define a compatible `__hash__`.

## Logical AND / OR (`and` / `or`)

| Operator | Meaning | Example |
| --- | --- | --- |
| `and` | logical AND (short-circuit) | `a and b` |
| `or` | logical OR (short-circuit) | `a or b` |

Both are **keywords**, not symbols — there is no `&&` / `||`. They short-circuit and
return **one of the operands** (Python semantics), not a forced `Boolean`:

```pycp
io.print(1 or 2)        // 1   (left is truthy -> result is the left operand)
io.print(0 or "x")      // x   (left is falsy  -> result is the right operand)
io.print(3 and 4)       // 4
io.print(None and 5)    // None
```

Precedence follows Python: `or` is looser than `and`, which is looser than `not`,
which is looser than comparison. So `a or b and c` parses as `a or (b and c)` and
`not a and b` parses as `(not a) and b`.

```pycp
if x > 0 and x < 10 {
    // both conditions hold
}
```

Truthiness follows `__boolean__` (see [magic-methods.md](magic-methods.md)).

## Logical negation (`not` / `!`)

| Operator | Meaning | Example |
| --- | --- | --- |
| `not` | logical NOT (prefix) | `not x` |
| `!` | alias of `not` | `!x` |

Returns a `Boolean`. Precedence follows Python: `not` binds **looser** than
comparison, so `not a == b` parses as `not (a == b)` and `not x in y` parses as
`not (x in y)`. Both forms may be chained (`!!x`, `not not x`).

```pycp
if not done {
    // ...
}
```

Truthiness follows `__boolean__` (see [magic-methods.md](magic-methods.md)): `not 0`,
`not None`, `not ""` and `not []` are all `True`.

## Membership

| Operator | Meaning | Example |
| --- | --- | --- |
| `in` | membership test | `value in container` |

```pycp
if x in items {
    // ...
}
```

`x in obj` calls `obj.__contains__(x)`. If the object does not define
`__contains__` but is iterable (has `__iterator__`), it is iterated and each element
compared with `==` until a match is found. If neither applies, a `TypeError` is
raised. The result is a `Boolean`.

Supported right-hand operands: `List`, `FixedList`, `String` (substring semantics),
`pycp.range` (iterated), `Map` (key membership via `__contains__`), the results of
`Map.keys()` / `Map.values()`, and any user class defining `__contains__`. A `Map`
supports `key in m` but is still not iterable in `for ... in`. See
[containers.md](containers.md) and [magic-methods.md](magic-methods.md).

## Member access (`of`)

`a of b` is reverse member access: it is equivalent to `b.a`. The left operand must
be a bare identifier (the attribute name, not a value), and the right operand is any
expression. `of` is **right-associative**: `a of b of c` parses as `a of (b of c)`,
i.e. `(c.b).a`.

```pycp
io.print(name of user)          // user.name
io.print(val of inner of root)  // (root.inner).val
io.print((getVal of obj)())     // obj.getVal()
```

Like `.`, `of` binds tightest (postfix); the right operand may carry a full postfix
chain (`a of b.c`, `a of obj[0]`, `a of obj.method()`).

## Bitwise shift (`<<` / `>>`)

| Operator | Meaning | Example |
| --- | --- | --- |
| `<<` | left shift | `a << b` |
| `>>` | right shift | `a >> b` |

Left-associative, and — as in C and Python — **looser than `+` / `-` but tighter than
comparison**:

```pycp
io.print(1 + 2 << 3)      // (1 + 2) << 3  == 24
io.print(1 << 2 + 3)      // 1 << (2 + 3)  == 32
io.print(1 << 2 << 3)     // (1 << 2) << 3 == 32
```

The operands are dispatched through `__left_shift__` / `__right_shift__` (see
[magic-methods.md](magic-methods.md)), so user classes can define them. Among the
built-in types, `Integer` implements them, and so does `sstream.StringStream` — for a
string stream, `<<` **appends** and returns the stream itself, which is what makes
`ss << "a" << 1` chain (see [builtins.md](builtins.md)).

`Integer` shifts follow **Python** semantics, which differ from C in the edge cases:

- A **negative shift count** raises `ValueError: Negative shift count is not
  supported.` (C leaves it undefined.)
- **Left shift overflow** raises `OverflowError`: `1 << 63` does not silently wrap
  to `INT64_MIN`; only results representable in `int64_t` are produced
  (`-1 << 63 == -9223372036854775808` is representable, `0 << n == 0`).
- **Right shift** truncates to 64 bits: a shift count **>= 64** yields `0` for a
  non-negative operand and `-1` for a negative one (`-8 >> 64 == -1`).
- A **negative left operand** is shifted as two's complement: right shift is an
  *arithmetic* shift (`-8 >> 1 == -4`, `-256 >> 4 == -16`), not a logical one.
- No numeric promotion: `Integer << Float` raises `TypeError` (as in Python).

## Bitwise operators

| Operator | Meaning | Magic method |
| --- | --- | --- |
| `|` | bitwise OR | `__or__` |
| `^` | bitwise XOR | `__xor__` |
| `&` | bitwise AND | `__and__` |
| `<<` | left shift | `__left_shift__` |
| `>>` | right shift | `__right_shift__` |

```pycp
io.print(6 | 3)   // 7
io.print(6 ^ 3)   // 5
io.print(6 & 3)   // 2
io.print(1 << 3)  // 8
```

Bitwise operators accept the integer family (`Integer` / `Boolean`). `Boolean`
operands produce a `Boolean` result; other integer operands produce an `Integer`.
`Float` and `Decimal` raise `TypeError`. User classes can participate by defining
the corresponding magic methods. The unary bitwise complement `~` is not supported.

## Precedence (low → high)

1. Logical OR (left-assoc, short-circuit): `or`
2. Logical AND (left-assoc, short-circuit): `and`
3. Logical negation (prefix, right-assoc): `not` `!`
4. Comparison / membership (chained, short-circuit): `<` `>` `<=` `>=` `==` `!=` `in`
5. Bitwise OR (left-assoc): `|`
6. Bitwise XOR (left-assoc): `^`
7. Bitwise AND (left-assoc): `&`
8. Shift (left-assoc): `<<` `>>`
9. Addition / subtraction (left-assoc): `+` `-`
10. Multiplication / division (left-assoc): `*` `/`
11. Power (right-assoc): `**`
12. Unary minus (right-assoc): `-x`
13. Member access / call / index (highest): `.` `of` `()` `[]`

Because power binds tighter than unary minus, `-2 ** 2` evaluates as `-(2 ** 2)`.

Member access and indexing bind tighter than every binary operator, including
bitwise OR, so `a | b.c` parses as `a | (b.c)` and `a | b[c]` parses as
`a | (b[c])`. Parenthesize to apply the operator first: `(a | b).c`.

Comparison binds looser than arithmetic, so `a + 1 > b * 2` parses as
`(a + 1) > (b * 2)`.

Because `not` is looser than comparison, `not 2 == 1` parses as `not (2 == 1)`.

Because `and` binds tighter than `or`, `True or False and False` parses as
`True or (False and False)` and evaluates to `True`.

Comparison chaining uses Python semantics: `a < b < c` is equivalent to
`a < b and b < c`, with short-circuit evaluation and each intermediate operand
(`b`) evaluated only once. The result is always a `Boolean`. Use parentheses to
force pairwise comparison, e.g. `(a < b) == False`.

## Not supported

- Modulo: `%`.
- Unary bitwise complement: `~`.
- Augmented assignment: `+=` `-=` etc. (see [variables-and-assignment.md](variables-and-assignment.md)).
- The ternary `a if c else b`.
- `not in` — write `not (a in b)` instead.

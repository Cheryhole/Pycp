# Control Flow

Pycp uses `if` / `elif` / `else`, `loop` loops, `for ... in`, and `break`. There is
no `while` keyword and no `continue`.

## if / elif / else

```pycp
if x > 0 {
    io.print("positive")
} elif x == 0 {
    io.print("zero")
} else {
    io.print("negative")
}
```

- `else if` is **not** valid; use `elif`.
- The condition is a comparison/boolean expression (no `and`/`or`; nest `if` instead).

## loop

`loop` has two forms:

| Form | Semantics |
| --- | --- |
| `loop if <cond> { }` | conditional loop (`while`): run while `cond` is true |
| `loop { }` | infinite loop (equivalent to `while true`); exit with `break` |

There is no `while` keyword: `loop if` is Pycp's `while`, and `loop { }` runs forever
until a `break`:

```pycp
loop if running {
    step()
}

i = 0
loop {
    i = i + 1
    if i >= 3 { break }
}
```

Counting and range iteration use `for` with `pycp.range` (see
[for ... in](#for--in)):

```pycp
for i in pycp.range(3) {
    io.print(i)        // 0, 1, 2
}

for n in pycp.range(1, 6) {
    io.print(n)        // 1, 2, 3, 4, 5
}

for n in pycp.range(0, 11, 2) {
    io.print(n)        // 0, 2, 4, 6, 8, 10
}
```

- **Renamed (2026-10-11)**: the earlier keyword `repeat` was renamed to `loop`
  (`repeat if` → `loop if`). `repeat`, `to` and `by` are now ordinary identifiers.
- **Removed counting forms**: `repeat <N> { }`, `repeat <N> as <i> { }` and the range
  forms `repeat from <a> to <b> [by <s>] [as <i>]` no longer parse — write
  `for i in pycp.range(N)` instead.

## loop as an expression: `break <value>`

`loop { }` is an **expression**. Its value is the value given to `break` (Rust-style):

```pycp
n = 0
result = loop {
    n = n + 1
    if n >= 5 { break n }
}
io.print(result)          // 5

v = loop { break }        // bare break -> the value is None
io.print(v == None)       // True
```

- `break <value>` is only allowed inside `loop { }`. Using it inside `loop if { }` or
  `for ... in { }` is a **compile-time error** (`break with a value is only allowed
  inside a 'loop { }' loop.`), matching Rust's restriction on `while` / `for`.
- `break` without a value inside `loop { }` yields `None`.
- Used as a statement (not assigned), the `loop { }` value is discarded.

## for ... in

Iterate over a container or other iterable:

```pycp
for item in my_list {
    io.print(item)
}
```

This uses the `__iterator__` / `__next__` protocol — see
[magic-methods.md](magic-methods.md).

### Ranges: `pycp.range`

`pycp.range` mirrors Python's `range` and returns an **iterable, re-iterable** object:

```pycp
import pycp

for i in pycp.range(10) {          // 0 .. 9
    io.print(i)
}
for i in pycp.range(10, 0, -2) {   // 10, 8, 6, 4, 2
    io.print(i)
}

r = pycp.range(0, 10, 2)
r.length()                         // 5
r[0]                               // 0   (indexing; negative indices allowed)
r[-1]                              // 8
4 in r                             // True (membership test)
```

- Three forms: `range(stop)` / `range(start, stop)` / `range(start, stop, step)`.
- `stop` is **exclusive** (the removed `repeat from ... to ...` was inclusive).
- `step` may be negative; `step == 0` raises `ValueError`; an out-of-range index
  raises `IndexError`; non-integer arguments raise `TypeError`.
- The same object can be iterated repeatedly (each `for` gets a fresh iterator).

## break

`break` exits the innermost loop:

```pycp
loop {
    if done {
        break
    }
}
```

`break <value>` additionally returns a value — but only from `loop { }` (see
[loop as an expression](#loop-as-an-expression-break-value)).

`continue` is **not** supported; restructure with `if`.

## Quirks

- Statements are separated by newlines; a block body is wrapped in `{}`.
- Inside `() [] {}`, newlines are ignored (implicit line continuation), so a loop
  header may span lines only within brackets.

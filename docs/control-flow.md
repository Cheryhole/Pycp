# Control Flow

Pycp uses `if` / `elif` / `else`, `loop` loops, `for ... in`, `break`, and
`continue`. There is no `while` keyword; use `loop if` or `loop { } + break`.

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
- The condition is a boolean expression; `and` / `or` / `not` are supported.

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

let i = 0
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

## loop as an expression: `break <value>`

`loop { }` is an **expression**. Its value is the value given to `break` (Rust-style):

```pycp
let n = 0
let result = loop {
    n = n + 1
    if n >= 5 { break n }
}
io.print(result)          // 5

let v = loop { break }        // bare break -> the value is None
io.print(v == None)       // True
```

- `break <value>` is only allowed inside `loop { }`. Using it inside `loop if { }` or
  `for ... in { }` is a **compile-time error** (`break with a value is only allowed
  inside a 'loop { }' loop.`), matching Rust's restriction on `while` / `for`.
- `break` without a value inside `loop { }` yields `None`.
- Used as a statement (not assigned), the `loop { }` value is discarded.
- AOT lowers this the same way (a per-loop value slot plus a native loop), and the
  invalid forms above abort AOT generation with the same diagnostic. See
  [aot.md](aot.md).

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

let r = pycp.range(0, 10, 2)
r.length()                         // 5
r[0]                               // 0   (indexing; negative indices allowed)
r[-1]                              // 8
4 in r                             // True (membership test)
```

- Three forms: `range(stop)` / `range(start, stop)` / `range(start, stop, step)`.
- `stop` is **exclusive**.
- `step` may be negative; `step == 0` raises `ValueError`; an out-of-range index
  raises `IndexError`; non-integer arguments raise `TypeError`.
- The same object can be iterated repeatedly (each `for` gets a fresh iterator).

## match

`match` selects a branch by comparing a *scrutinee* against patterns. Every branch
starts with the `case` keyword. There are two forms:

- **Expression form** (`=>`): the matched branch evaluates its expression, whose
  value is the result of the whole `match` (so it can be assigned, passed as an
  argument, or used in a larger expression). Branch results may have different
  Pycp types.
- **Statement form** (`{ ... }`): the matched branch executes its statement block;
  the `match` produces no value.

```pycp
let label = match n {
    case 0              => "zero"
    case 1 or 2 or 3    => "small"
    case v if v > 100   => "big"
    case other          => "number " + pycp.String(other)
}

match cmd {
    case "quit" { running = False }
    case "help" { io.print(help_text) }
    case other  { io.print("unknown: " + other) }
}
```

### Patterns

| Pattern | Meaning |
| --- | --- |
| `<constant>` | compared with `==`. Constants are literals (`0`, `"a"`, `None`, `True`, `-5`, `1 + 2`), attribute access (`maths.PI`), parenthesised expressions, … |
| `<c1> or <c2> …` | matches if the scrutinee equals **any** of the constants; candidates are evaluated in source order and stop at the first match |
| `<name> if <cond>` | binds the scrutinee to `name`, then evaluates `<cond>`; matches when it is true |
| `<name>` | **binds** the scrutinee to `name` and always matches — the default branch |

- A **bare identifier** pattern is a *binding* (it always matches), never a constant.
  Write constants as literals / attribute access / parenthesised expressions.
- Guards (`if`) are supported on binding patterns (`<name> if <cond>`), after the
  binding is established. A false guard continues with the next branch.
- Branches are tried in source order and the first match wins.
- The **default binding branch must be the last branch**; it is a parse-time
  `SyntaxError` if any branch follows it.
- The `or` inside a pattern is an *alternatives* separator, not the logical `or`
  operator (see [operators.md](operators.md)).

### Branch bodies and scope

- An expression branch is `case <pattern> => <expression>`; a statement branch is
  `case <pattern> { <statements> }` (no `=>`). `case <pattern> {}` is a valid empty
  block; `case <pattern> => #{}` is an empty `Map` expression branch.
- **Statement and expression branches cannot be mixed in one `match`** — mixing is
  rejected at parse time with a `SyntaxError` naming the conflicting branch and
  expected form.
- With statement blocks the `match` is a **statement**. Using it in an expression
  position (for example the right-hand side of an assignment) is a **compile-time
  error**: `match with statement branches cannot be used as an expression.`
- The scrutinee is evaluated **exactly once** and reused by every branch.
- A branch binding (including a guard's `<name>`) is **lexically scoped to that
  branch**: it shadows any outer variable of the same name while the guard and
  branch body run, and the outer binding is restored afterwards. Different branches
  may reuse the same name independently.

### Errors

- If no branch matches and there is no default (bare-identifier) branch, a
  **`MatchError`** is raised in both the interpreter and AOT:
  `MatchError: match expression did not match any branch.`

### Limitations

- No destructuring (`case [a, b] => …`), no type narrowing, no exhaustiveness checking.
- Guards apply only to bare-identifier binding patterns, not to constant patterns.
- An `or` list must be written on **one line**: there is no line-continuation syntax,
  and wrapping it in parentheses changes the meaning — `("A" or "B")` is parsed as a
  single pattern atom whose value is the *logical* `or` of the two (i.e. `"A"`), not as
  an alternatives list.
- A `match` written inside `()` / `[]` / `#[...]` / `#{...}` cannot use multi-line branch bodies:
  newlines are suppressed inside brackets (implicit line continuation) while branches
  are separated by newlines. Compute the `match` into a variable first.
- Branches are separated by newlines only; commas are not accepted.

### In practice: the AOT compiler

The AST-structured AOT emitter (`src/stdlib/aot/emit_expr.pycp`) lowers `match`
expressions into ordered guarded C++ blocks with lazy branch condition evaluation,
explicit `Pycp::Compare` / `Pycp::is_true` runtime checks, C++-scoped binding
shadowing, and `Pycp::MatchError` on fallthrough — matching interpreter semantics
without relying on C++ native value operations.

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

## continue

`continue` skips to the next iteration of the **innermost** loop:

```pycp
for i in pycp.range(10) {
    if i == 3 {
        continue          // 3 is not summed
    }
    total = total + i
}
```

It works in all three loop forms, and the landing point is what you would expect:

| Loop form | `continue` jumps to |
| --- | --- |
| `loop if <cond> { }` | the condition check (`loop_start`) |
| `loop { }` | `loop_start` |
| `for <var> in <iterable> { }` | the `FOR_ITER` instruction, i.e. the next `__next__()` call |

- `continue` takes **no value** (it is not an expression), so it never interacts
  with the value of `loop { }`; only `break <value>` supplies it.
- It does not touch the operand stack, so `loop { }` still leaves exactly one value
  at its end.
- Like `break`, it affects only the innermost loop — nested loops each get their own.
- `continue` inside a function defined within a loop is a **compile-time error**
  (`continue is only allowed inside a loop.`), because a function body is a separate
  code object and must not jump into the enclosing loop.

## Quirks

- Statements are separated by newlines; a block body is wrapped in `{}`.
- Inside `() [] {}`, newlines are ignored (implicit line continuation), so a loop
  header may span lines only within brackets.

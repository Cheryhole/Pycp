# Variables & Assignment

## Declaring a variable: `let`

A name must be **declared** before it is bound or read. `let` is the declaration
keyword and accepts four forms:

| Form | Meaning |
| --- | --- |
| `let x` | declare `x`, bound to `None` |
| `let x: T` | declare `x` bound to `None`; `T` is an annotation only |
| `let x = value` | declare `x` and initialise it with `value` |
| `let x: T = value` | declare `x = value`; `T` is an annotation only |

```pycp
let counter = 0
let name: String = "pycp"
let pending                  // bound to None
let ratio: Float             // annotation only, also bound to None
```

- `let` creates the binding; re-declaring an existing writable name simply rebinds
  it. A `@readonly` binding still rejects reassignment
  (`AttributeError: cannot reassign read-only binding ...`).
- The type annotation is stored in the AST and **never** checked or evaluated at
  runtime — see [type-hints.md](type-hints.md).
- `let x` (and `let x: T`) binds the `None` singleton. Therefore `let a` and
  `let b` both refer to `None`, and `a == b` follows `None == None` (True).
  Use `let a = {}` / `let a = pycp.Object()` when you need an independent value.

## Assigning to a declared variable

Plain `=` only **rebinds an already declared name**. Assigning to a name that was
never declared raises `NameError: name 'x' is not defined`:

```pycp
let x = 10
x = x + 1          // OK: x was declared

y = 1              // NameError: name 'y' is not defined
```

The error is raised while the assignment executes, so it points at the offending
line:

```
File "demo.pycp", line 5
    y = 1
    ^
NameError: name 'y' is not defined
```

`delete` does **not** remove a `let` binding: `delete name` compiles to
`name.__delete__()`, so it only works on objects that implement that method.

## Assigning to attributes and elements

Attribute and index assignment do **not** declare anything and need no `let`;
they mutate the object on the left:

```pycp
let obj = Box()
obj.field = 5
let items = [1, 2, 3]
items[0] = "first"
```

Both route through the `__set_attribute__` / `__set_item__` magic methods when
defined — see [magic-methods.md](magic-methods.md).

The target of `=` may only be an identifier, an attribute access or an index
access. Literals, calls and function definitions are rejected at compile time.

## Augmented assignment

Augmented assignment operators (`+=`, `-=`, `*=`, `++`, etc.) are **not** supported.
Rewrite as a normal assignment — after the variable is declared:

```pycp
let i = 0
// instead of: i += 1
i = i + 1
```

## Deleting members and elements

`delete` removes an attribute or an element, or calls the target's `__delete__`:

```pycp
delete obj.field
delete items[0]
delete obj
```

Deleting an attribute/element that cannot be removed is an error.

## Scope

Declarations are **function-scoped**, like Python locals: a `let` anywhere inside a
function body — including inside `for`, `loop`, `loop if`, `match` and `if` blocks —
creates a variable local to that function call. Only declarations at the **module
top level** create module-global variables. A `let` inside a block is *not* limited
to that block; it is visible for the rest of the call.

```pycp
func walk(path) {
    let fpath = path
    for f in os.listdir(path) {
        fpath = os.join(path, f)   // local to this call of walk
        io.print(f)
        if os.is_dir(fpath) {
            walk(fpath)             // recursion gets its own `f` / `fpath` / iterator
        }
    }
}
```

A function's own loop variables, loop iterators and `match` scrutinee temporaries
are per-call as well, so recursion and nested calls never clobber each other.

`match` branch **bindings** (`case x ...` and `case x if cond ...`) are the exception
to function-scoped declarations: each branch gets its own lexical binding that
shadows an outer variable of the same name while that branch's guard and body run,
and the outer variable becomes visible again afterwards (see
[control-flow.md](control-flow.md#branch-bodies-and-scope)).

### Reading globals vs assigning them

There is no `global` / `nonlocal` declaration. A name that is **only read** inside a
function resolves to the module global:

```pycp
let limit = 10

func below(n) {
    return n < limit       // reads the module global `limit`
}
```

But **any declaration or assignment to a name inside a function makes it local for
that whole function**, so a function cannot both read and assign a module global of
the same name — like Python's `UnboundLocalError`, the read resolves to the (not yet
initialised) local slot:

```pycp
let total = 0

func bad() {
    let total = total + 1      // NameError: name 'total' is not defined
}
```

To mutate shared module state from a function, put it in a mutable container
(`List` / `Map`) or an object attribute and mutate that instead of rebinding the name:

```pycp
let count = [0]

func bump() {
    count[0] = count[0] + 1    // OK: mutates the list, no rebinding
}
```

## Quirks

- A name is readable from the point of its `let` onward within its scope;
  reading it earlier raises a "not defined" error.
- The keyword `let` may not be used as an identifier — see
  [identifiers-and-keywords.md](identifiers-and-keywords.md).
- Assignment to an attribute or index routes through the `__set_attribute__` /
  `__set_item__` magic methods when defined — see [magic-methods.md](magic-methods.md).
- A binding marked `@readonly` (or created via `pycp.readonly`) cannot be reassigned
  — see [decorators.md](decorators.md).
- `@decorator name = value` and the `func name() {}` / `class Name {}` sugar are
  declarations: they bind `name` without a preceding `let`.

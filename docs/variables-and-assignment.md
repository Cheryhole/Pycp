# Variables & Assignment

## Assignment

Bind a value to a name with `=`. The target may be a plain identifier or an
attribute/index access.

```pycp
x = 10
name = "pycp"
obj.field = 5
items[0] = "first"
```

- There is **no** `var` / `let` keyword. Assignment both declares and (re)binds.
- Assignment is a statement, separated from other statements by a newline.
- Multiple assignment / tuple unpacking is **not** supported in the core language.

## Augmented assignment

Augmented assignment operators (`+=`, `-=`, `*=`, `++`, etc.) are **not** supported.
Rewrite as a normal assignment:

```pycp
// instead of: i += 1
i = i + 1
```

## Deleting a binding

`delete` removes a name, attribute, or element:

```pycp
delete x
delete obj.field
delete items[0]
```

Deleting a name that does not exist, or an attribute/element that cannot be removed,
is an error.

## Scope

Scope follows Python: **an assignment anywhere inside a function body creates a
variable local to that function call**, including assignments nested inside `for`,
`loop`, `loop if`, `match` and `if` blocks. Only assignments at the **module top
level** create module-global variables.

```pycp
func walk(path) {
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

### Reading globals vs assigning them

There is no `global` / `nonlocal` declaration. A name that is **only read** inside a
function resolves to the module global:

```pycp
limit = 10

func below(n) {
    return n < limit       // reads the module global `limit`
}
```

But **any assignment to a name inside a function makes it local for that whole
function**, so a function cannot both read and assign a module global of the same
name — like Python's `UnboundLocalError`, the read resolves to the (not yet
initialised) local slot:

```pycp
total = 0

func bad() {
    total = total + 1      // NameError: name 'total' is not defined
}
```

To mutate shared module state from a function, put it in a mutable container
(`List` / `Map`) or an object attribute and mutate that instead of rebinding the name:

```pycp
count = [0]

func bump() {
    count[0] = count[0] + 1    // OK: mutates the list, no rebinding
}
```

## Quirks

- A name is visible from the point of its first assignment onward within its scope.
- Read-before-assign raises a "not defined" error.
- Assignment to an attribute or index routes through the `__set_attribute__` /
  `__set_item__` magic methods when defined — see [magic-methods.md](magic-methods.md).
- A binding marked `@readonly` (or created via `pycp.readonly`) cannot be reassigned
  — see [decorators.md](decorators.md).

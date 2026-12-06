# Identifiers & Keywords

## Identifiers

An identifier is `[a-zA-Z_][a-zA-Z0-9_]*`. Identifiers name variables, functions,
classes, modules, and parameters.

```pycp
let count = 0
let my_value_2 = "x"
let _func = func() {}
```

## Keywords (reserved words)

The following 28 tokens are reserved and cannot be used as identifiers:

```
func  return  if  elif  else  None  True  False  let
import  from  as  class  inherits  loop  match  break  continue
delete  for  in  or  and  not  of
try  catch  throw
```

> **Released (2026-10-11)**: `repeat`, `to` and `by` are no longer reserved — they are
> ordinary identifiers now. `repeat if` was renamed to `loop if`, and the
> `repeat ... from a to b [by s] [as i]` counting/range forms were removed (use
> `for i in pycp.range(...)` — see [control-flow.md](control-flow.md)).
>
> `as` is used **only** by import aliases (`import a as b`,
> `from a import b as c`).

## Not keywords (common pitfalls)

- **`self`** is not a keyword. It is merely the conventional name for the first
  parameter of a method. You may name it anything.
- **`this`** is not a keyword. It is the module function `moduletools.this`, which
  returns the current module object.
- **`super`** is not a keyword. It is the `classtools.super` function used for
  superclass method dispatch.
- **`private` / `public` / `readonly`** are not keywords. They are decorator
  functions (`pycp.private` / `pycp.public` / `pycp.readonly`, also exported by
  `classtools`). Written as `@private` etc. they apply a binding-level visibility
  marker — see [decorators.md](decorators.md).
- **`and` / `or`** are language keywords (as listed above); `&&` / `||` are not
  operators. `not` is also a keyword in the main language; inside preprocessor
  `#if` conditions it is recognized separately by the preprocessor.

## Quirks

- Comparison and arithmetic operators are not identifiers; they are separate tokens.
- Module names in `import` / `from` may be dotted (`import pkg.sub`,
  `from pycp.exceptions import ValueError`); without `as` only the first segment is
  bound — see [modules.md](modules.md).

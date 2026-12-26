# Containers

Pycp has three built-in container types: `List`, `FixedList`, and `Map`.

## List

A `List` is a mutable, growable sequence. Literal syntax uses square brackets.

```pycp
let nums = [1, 2, 3]
let empty = []
nums.append(4)
nums[0] = 10
let first = nums[0]        // positive index
let last = nums[-1]        // negative index counts from the end
let size = nums.length()
```

- Indexing supports negative indices.
- Mutation (`append`, element assignment) routes through `__set_item__` /
  `__get_item__` when defined.
- Common methods: `length()`, `append`, `extend`, `insert`, `remove`, `pop`,
  `index`, `count`, `contains`, `reverse`, `sort`, `clear`, `copy`.
- Membership uses `in` / `contains`:

```pycp
let nums = [1, 2, 3]
io.print(2 in nums)          // True
io.print(nums.contains(2))   // True
let copy = nums.copy()
copy.append(4)               // nums is unchanged
```

## FixedList

A `FixedList` is an **immutable, fixed-length** sequence (the analog of Python's
`tuple`). It is produced by:

- variadic `*args` collection in function calls — see [parameters.md](parameters.md);
- explicit construction `FixedList(items...)`;
- the **`#[...]` literal** (`#[1, 2]`, `#[]`) — see
  [literals.md](literals.md#fixedlist-literal--and-map-literal); elements evaluate left to right
  like `[...]`, but the result is immutable. `#` is not an identifier, so `f` /
  `fixed` / `map` remain ordinary variables and `f[0]` is normal indexing.

```pycp
let pair = FixedList(1, 2)
let lit = #[1, 2]
let a = pair[0]
let combined = pair + FixedList(3)   // returns a new FixedList
```

- It does **not** support `append` or element assignment.
- It supports read-only indexing (including negative), concatenation with `+`, and
  `__hash__` (so it can be used as a `Map` key).
- Elements are not incref'd on construction; treat it as a value type.

## Map

A `Map` is a mutable key/value mapping (the analog of Python's `dict`). Literal syntax
uses `#{...}`; plain `{...}` is always a code block.

```pycp
let m = #{"a": 1, "b": 2}
let empty = #{}
m["c"] = 3
let val = m["a"]
let has = m.has("a")             // or: "a" in m.keys()
let keys = m.keys()              // FixedList of keys
let vals = m.values()            // List of values
let copy = m.copy()
```

- Common methods: `length`, `keys`, `values`, `items`, `get`, `has`, `remove`,
  `update`, `clear`, `copy`.
- `keys()` returns a `FixedList`; `values()` returns a `List`. Both support `in`:
  `k in m.keys()`, `v in m.values()`.
- Keys must be hashable (implement `__hash__`); `FixedList` is hashable, `List` is not.
- Numeric keys use one shared numeric equality/hash contract: `Boolean`, `Integer`,
  `Float` and `Decimal` that compare equal share a key (`m[1]`, `m[True]`, `m[1.0]`
  and `m[Decimal("1.00")]` all address the same entry).
- `Map` conversion aligns with the `Map(...)` constructor and the `__map__` magic
  method. An `obj.__map__()` view is live: `keys()`, `values()`, `items()`, `get()`,
  `has()`, `in`, `copy()` and `==` all reflect the object's current members and
  writes through the view update the object. `remove()`, `update()` and `clear()`
  also forward to the owner; nested views (`view.__map__()`) and repeated views
  share the same owner. The view holds a strong reference to its owner, so it
  remains safe if the original owner variable goes out of scope first.

## Membership (`in`)

Test membership with `in`:

```pycp
import io
import pycp

io.print(1 in [1, 2, 3])                  // True   (List)
io.print(1 in pycp.FixedList([1, 2, 3]))  // True   (FixedList)
io.print("ell" in "hello")                // True   (String substring)
let m = #{"a": 1, "b": 2}
io.print("a" in m.keys())                 // True   (Map key)
io.print(1 in m.values())                 // True   (Map value)
```

- `List` / `FixedList` scan their elements with `==` through the shared comparison
  entry; nested containers recurse with value equality. Self-referential and
  cyclic containers are handled by an active-pair guard (co-inductive equality),
  so comparisons terminate. `index`, `count`, `remove` and `in` use the same
  equality protocol.
- `String` uses substring semantics; a non-String left operand raises `TypeError`.
- `Map` supports `key in m` for key membership, implemented by `__contains__`.
  It is still not iterable in `for ... in`; use `m.keys()` (a `FixedList`) or
  `m.values()` (a `List`) for iteration.
- A user class may define `__contains__`; otherwise an iterable object is scanned
  element-wise. A non-iterable object without `__contains__` raises `TypeError`.
- `pycp.range` objects are iterable, so `x in pycp.range(...)` works through that
  fallback (see [control-flow.md](control-flow.md)).

See [operators.md](operators.md) and [magic-methods.md](magic-methods.md).

## Container literals & line continuation

Inside `[]`, `#[...]` and `#{...}`, newlines are ignored, so multi-line literals are allowed:

```pycp
let matrix = [
    1, 2, 3,
    4, 5, 6,
]
```

A trailing comma is permitted in list and map literals.

## Quirks

- There is no tuple-vs-list distinction in mutation expectations at the type level;
  use `FixedList` when you need immutability.
- `Map` literal syntax is `#{...}`, always distinct from a code block `{...}`; the
  lexer does not infer meaning from expression context.
- Comprehensions are **not** part of the core language.

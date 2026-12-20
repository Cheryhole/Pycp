# Magic Methods

Magic methods customize operator and protocol behavior for user-defined types. The
authoritative list is `magic_thunks()` in `src/object/PycpMagic.cpp` (33 entries).

## Arithmetic & comparison (1 parameter `value`)

| Method | Trigger |
| --- | --- |
| `__addition__` | `self + value` |
| `__subtraction__` | `self - value` |
| `__multiplication__` | `self * value` |
| `__division__` | `self / value` |
| `__power__` | `self ** value` |
| `__left_shift__` | `self << value` |
| `__right_shift__` | `self >> value` |
| `__or__` | `self \| value` |
| `__xor__` | `self ^ value` |
| `__and__` | `self & value` |

> `<<` is implemented by `Integer` (bitwise shift) and by
> `sstream.StringStream` (append to the stream, returning the stream itself).
> Bitwise operators dispatch through the same virtual-method path as arithmetic;
> `Integer` / `Boolean` implement them, and user classes may define the methods.

| `__less_than__` | `self < value` |
| `__less_equal__` | `self <= value` |
| `__equal__` | `self == value` |
| `__not_equal__` | `self != value` |
| `__greater_than__` | `self > value` |
| `__greater_equal__` | `self >= value` |
| `__contains__` | `value in self` |

`__contains__` returns a `Boolean`. When a type does not define it, the default
implementation iterates the object (if it has `__iterator__`) and compares elements
with `==`, raising `TypeError` if the object is not iterable. See
[containers.md](containers.md) and [operators.md](operators.md).

### Comparison method contract

- `__equal__` / `__not_equal__` may return any object; the runtime applies the
  normal Pycp truthiness protocol (`None`, `0`, `""` are false) and converts the
  result to a `Boolean`. Returning `null` from the method raises `TypeError`.
- If only `__equal__` is defined, `!=` is the negation of the normalized `==`
  result; if only `__not_equal__` is defined, `==` is its negation; if neither
  is defined, instances compare by identity.
- For `a == b` / `a != b`, the left operand's comparison protocol is used when
  its class defines one. If it does not, the right operand's protocol is tried
  with operands swapped. When both define a protocol, the left operand wins;
  users defining contradictory comparisons are responsible for symmetry.
- There is currently no `NotImplemented` object or separate reflected method:
  ordering comparisons (`<`, `<=`, `>`, `>=`) still dispatch only to the left
  operand's method.

## Indexing & attributes

| Method | Trigger | Parameters |
| --- | --- | --- |
| `__get_item__` | `self[key]` | `value` |
| `__set_item__` | `self[key] = value` | `key`, `value` |
| `__delete_item__` | `del self[key]` | `value` |
| `__get_attribute__` | `self.attr` | `value` |
| `__set_attribute__` | `self.attr = value` | `key`, `value` |
| `__delete_attribute__` | `del self.attr` | `value` |

## Conversion & introspection (0 parameters)

| Method | Trigger / meaning |
| --- | --- |
| `__integer__` | convert to `Integer` |
| `__float__` | convert to `Float` |
| `__string__` | convert to `String` (used by `print`) |
| `__raw_string__` | raw/repr form (used when rendering containers) |
| `__boolean__` | truthiness test |
| `__list__` | convert to `List` |
| `__map__` | convert to `Map` |
| `__hash__` | hash value (for map keys) |
| `__iterator__` | return an iterator |
| `__next__` | return the next element (iteration protocol) |
| `__negation__` | `-self` |
| `__inspect__` | list attribute names (dir-like) |
| `__delete__` | object deletion hook |

## Special methods (not in the thunk table)

These are dispatched directly by the VM/codegen:

- `__initialize__(self, ...)` — constructor, called on instantiation.
- `__call__(self, ...)` — makes an instance callable.
- `__name__` / `__class__` — pseudo-attributes returning the type name / class.

## Example

```pycp
class Vector {
    func __initialize__(self, x, y) {
        self.x = x
        self.y = y
    }
    func __addition__(self, other) {
        return Vector(self.x + other.x, self.y + other.y)
    }
    func __string__(self) {
        return "(" + self.x + ", " + self.y + ")"
    }
}

let v = Vector(1, 2) + Vector(3, 4)
io.print(v)   // (4, 6)
```

## Quirks

- All comparison operators (`==`, `!=`, `<`, `<=`, `>`, `>=`) return a `Boolean`
  — see [operators.md](operators.md).
- `__raw_string__` is used when a value appears inside a container's rendered form,
  while `__string__` is used for `print` of the value directly.
- Numeric types do **not** define arithmetic magic methods of their own; math lives in
  the `maths` standard library instead.

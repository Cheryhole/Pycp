# Strings

`String` is immutable. Literals use double quotes; indexing returns a one-byte
`String`. **Pycp strings are byte strings**: `length()`, indexes, iteration,
`substr`, `find` and `split`/`replace` all count **bytes**, not Unicode code
points. Embedded NUL bytes (`"\0"`, `"\x00"`, `"\u0000"`) are preserved by all
string operations and by bytecode serialization; only the C API boundary
(`PycpCAPI_String(const char*)` / `String::FromCString`) is NUL-terminated.

```pycp
let s = "abcdef"
s.length()          // 6
s[0]                // "a"
s[-1]               // "f"
s.substr(1, 4)      // "bcd"
s.substr(-3)        // "def"
"你好".length()       // 6 (UTF-8 bytes, not 2 code points)
"a\0b".length()     // 3 (NUL is a normal byte)
```

Interpolated string literals (`f"..."`) use the ordinary String protocol; see
[literals.md](literals.md#f-strings-interpolated-strings).

## Methods

| Method | Effect |
| --- | --- |
| `length()` | number of bytes |
| `substr(start, stop=None)` | byte substring; negative indexes count from the end; out-of-range values are clamped, `stop < start` returns `""` |
| `startswith(prefix)` | whether the string starts with `prefix` |
| `endswith(suffix)` | whether the string ends with `suffix` |
| `find(sub, start=0, end=length)` | first byte index of `sub`, or `-1` if absent |
| `contains(sub)` | whether `sub` occurs (also `sub in s`) |
| `replace(old, new, count=-1)` | replace occurrences; `count` limits replacements |
| `split(sep=None, maxsplit=-1)` | split into a `List`; no separator splits on whitespace |
| `join(iterable)` | join a `List` / `FixedList` of strings with this separator |
| `strip(chars=None)` | trim whitespace or the given characters |
| `lstrip(chars=None)` / `rstrip(chars=None)` | trim the left / right side |
| `upper()` / `lower()` | ASCII case conversion |
| `isdigit()` | non-empty and every byte is `0`–`9` |
| `is_int()` | optional `+`/`-`, then at least one digit |
| `is_float()` | optional `+`/`-`, at most one `.`, at least one digit |

`isdigit`, `is_int` and `is_float` are **syntax checks**, not numeric conversions;
use `pycp.Integer(s)` / `pycp.Float(s)` when a numeric value is needed. Both
numeric constructors parse strictly: the whole string must be consumed, with no
leading/trailing/interior whitespace, no trailing characters and no base prefix;
invalid input raises `ValueError` (integer overflow raises `ValueError` describing
the range). `pycp.Integer("-9223372036854775808")` is accepted.

## Membership

`in` on a `String` tests substring presence:

```pycp
io.print("ell" in "hello")   // True
```

## Examples

```pycp
import io
import pycp

let s = "a-b-c"
io.print(s.replace("-", "_"))          // a_b_c
io.print("123".isdigit())              // True
io.print("+12".is_int(), "1.5".is_float())
io.print(pycp.String(", ").join(["a", "b", "c"]))  // a, b, c
```

See [containers.md](containers.md) for `List` / `Map` and [operators.md](operators.md)
for comparison operators.

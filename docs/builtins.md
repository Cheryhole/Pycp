# Standard Library (no built-in functions or objects)

Pycp has **no built-in functions and no built-in objects**. Nothing exists in the
global scope without an `import`. In particular, `print` is **not** built-in: it lives
in the `io` module as `io.print` and must be imported first.

```pycp
import io
io.print("hello", "world")
```

or, to use the short name:

```pycp
from io import print
print("hello", "world")
```

All functionality is provided by standard-library modules you import. There is no
global `len`, `type`, `range`, etc. — use the corresponding module functions.

## Standard library modules

| Module | Notable functions |
| --- | --- |
| `io` | `print`, `input`, `File`, `io.stdout`, `io.stdin`, `io.stderr` |
| `pycp` | `insp`, `typeof`, `exec`, `eval`, `local_scope`, `global_scope`, `range`, `argv`, `Ellipsis`, type constructors (`String`, `Integer`, `Boolean`, `Float`, `Decimal`, `List`, `FixedList`, `Map`, `Object`), and visibility decorators |
| `sstream` | `StringStream` — mutable string stream appended to with `<<` (C++ `std::stringstream` counterpart) |
| `classtools` | `super`, and visibility decorators `private`/`public`/`readonly` |
| `moduletools` | `this`, `as_program`, `as_library`, `role`, `is_program`, `is_library` |
| `maths` | `abs`, `floor`, `ceil`, `round`, `pow`, `divmod`, `sqrt`, `exp`, `log`, `sin`, `cos`, `gcd`, `lcm`, `isqrt`, `factorial`, ... |
| `os` | `mkdir`, `listdir`, `remove`, `rmdir`, `rename`, `copy`, `move`, `join`, `basename`, `dirname`, `exists`, `is_file`, `is_dir`, `stat`, `size`, `mtime`, `chmod`, `getenv`, `getcwd`, `chdir`, `exe_dir`, `stdlib_dir`, `system`, `run`, `File` |
| `json` | `load`, `dump` |
| `time` | `time`, `monotonic`, `sleep` (see below) |
| `bytecode` | `compile`, `dump`, `eval_manifest`, `load_set`, `aot_config`, `char_code`, `code_char`, `sanitize_module_name` |
| `ast` | `parse`, `dump`, `type_of` |
| `argparse` | `ArgumentParser` — pure-Pycp command-line parsing (see [argparse.md](argparse.md)) |
| `typehints` | comment-only type names and type-expression objects (see [type-hints.md](type-hints.md)) |
| `aot` | AST-structured AOT compiler, invoked with `pycp -m aot` (see [aot.md](aot.md)) |

### `io.print`

```pycp
import io
io.print("a", "b", sep=", ", end="!\n", file=io.stdout, flush=False)
```

- `sep` (default `" "`) and `end` (default `"\n"`) are keyword-only.
- `file` is duck-typed: any object with a `write` method works.
- `flush` is coerced via `__boolean__`.

### `pycp` introspection

```pycp
import pycp
pycp.insp(obj)      // list attribute names
pycp.typeof(obj)    // type name
```

### `pycp` scopes, `eval` and `exec`

`pycp.local_scope()` / `pycp.global_scope()` return **live views** of the calling
frame's scopes (type `Scope`): `s["name"]` reads/writes the scope directly,
`"name" in s` tests membership, and `s.keys()` lists visible names. At module top
level both views refer to the same namespace. A view used after its frame has
exited raises `RuntimeError`, never a dangling access.

`pycp.eval(source, l=None, g=None)` evaluates exactly **one expression** and
returns its value; a statement (or several statements) raises `ValueError`.
`pycp.exec(source, l=None, g=None)` executes statements (use `let` to declare new
names, as elsewhere in the language). Both accept optional `Scope` objects:

- neither `l` nor `g`: the caller's local and global scopes;
- only `g`: `global = g`, `local = g` (Python's rule);
- only `l`: `local = l`, `global` = caller's global scope;
- both: each as given.

Passing a non-`Scope` as `l`/`g` raises `TypeError`. The legacy positional form
`pycp.exec(code, globals_map)` is unchanged.

```pycp
import pycp

let g = pycp.global_scope()
g["x"] = 5
io.print(pycp.eval("x + 1"))                   // 6
let s = pycp.local_scope()
pycp.exec("let y = 7", l = s)
io.print(s["y"])                               // 7
```

### `pycp.range`

`pycp.range(...)` mirrors Python's `range` and returns an iterable, re-iterable
object (see [control-flow.md](control-flow.md)):

```pycp
let r = pycp.range(0, 10, 2)
for i in r { /* 0, 2, 4, 6, 8 */ }
r.length()          // 5
r[-1]               // 8
```

### `maths`

Numeric math is intentionally **not** on the core numeric types; use `maths`:

```pycp
import maths
let n = maths.floor(3.9)   // 3
let r = maths.sqrt(2)
```

### `os`

Filesystem, process environment and command execution (aligns with Python's `os` /
`subprocess`):

```pycp
import os

os.mkdir("out", True)               // mkdir(path, parents=True)
let p = os.join("out", "a.txt")
let f = os.File(p, "w")                 // same type as io.File
f.write("hi")
f.close()

os.is_file(p)                       // True
os.size(p)                          // bytes
os.stat(p)                          // Map{"size","is_file","is_dir","mtime"}
os.chmod(p, 384)                    // 0600; on Windows only the read-only bit applies

os.getcwd()                         // current directory
os.chdir("out")                     // NOTE: also affects module lookup (cwd layer)

// Command execution (subprocess-style):
os.system("echo hi")                // via shell, inherits stdio -> Integer exit code
os.run("echo hi")                   // via shell, captured   -> Map{"code","stdout","stderr"}
os.run(["echo", "hi"])              // argv, NO shell        -> same Map
os.run("sleep 5", timeout = 0.5)    // kills child, throws pycp.exceptions.TimeoutError
```

- `remove` deletes a file (use `rmdir` for an empty directory).
- `run` accepts a `String` (shell) or a `List` of strings (argv, executed directly
  without a shell); other types raise `TypeError`.
- `run(..., timeout=seconds)` waits at most the given number of finite,
  non-negative seconds; on expiry the entire child process tree (POSIX process
  group / Windows Job Object) is terminated and `pycp.exceptions.TimeoutError`
  is raised. Without `timeout` the call waits indefinitely.
- `run` captures stdout/stderr via anonymous pipes (no temporary files) with a
  1 MiB per-stream cap; exceeding the cap retains the **last** 1 MiB of output
  and continues draining so the child never blocks.
- `time.time()` and `time.monotonic()` return `Float` seconds; `time.sleep(sec)`
  blocks for a non-negative number of seconds.
- `copy` / `move` / `rename` are non-recursive; `move` uses same-volume rename.
- Command failures throw `RuntimeError`; `mtime` is epoch seconds.

### `sstream`

`StringStream` is the Pycp counterpart of C++ `std::stringstream`: a **mutable**
character buffer that you append to with `<<`:

```pycp
import io
import sstream

let ss = sstream.StringStream()          // or sstream.StringStream("init")
ss << "123"                          // append (any object, via its __string__)
ss << "a" << 1 << 2.5                // << returns the stream, so it chains
io.print(ss)                         // 123a12.5
ss.str()                             // "123a12.5"  (current contents)
ss.length()                          // 8           (bytes, like String.length)
ss.empty()                           // False
ss.clear()                           // empties, returns the stream itself
```

- `<<` accepts **any** object: `String` / `Integer` / `Float` / `Decimal` /
  `Boolean` use their text form, anything else falls back to its `__string__()`.
  If that does not return a `String`, a `TypeError` is raised.
- The constructor takes 0 or 1 argument; the argument must be a `String`
  (otherwise `TypeError`).
- `clear()` returns the stream itself (like `<<`), so `ss.clear().str()` works.
- There is **no extraction** (`>>`) yet: Pycp has no reference parameters, so
  `ss >> x` cannot write back into the caller's variable the way C++ does.
- Internally backed by `std::string`, so appending is amortised O(1) — unlike
  repeated concatenation of immutable `String`s, which is O(n²).

In practice the AOT compiler itself (`src/stdlib/aot`) accumulates generated C++
through `StringStream`: `out = out + …` becomes `out << …`, turning repeated
immutable-string concatenation into amortised linear appends.

`StringStream` is also the lowering target of f-string literals; see
[literals.md](literals.md#f-strings-interpolated-strings).

## Quirks

- `this`, `super`, `readonly`, `private`, `public` are **module functions /
  decorators**, not language keywords and not built-ins.
- Numeric operators are defined by magic methods (see
  [magic-methods.md](magic-methods.md)); arithmetic helpers (floor, sqrt, etc.) come
  from `maths`.
- Because there are no built-ins, every program begins by importing what it needs.

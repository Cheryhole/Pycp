# Modules & Packages

## import

```pycp
import io
import json as j
import pkg.sub                 // dotted path; binds `pkg`
import pycp.exceptions as exc  // alias binds the full (sub)module
```

- Module names may be **dotted paths**: `import pkg.sub` and
  `from pkg.sub import name` are both valid.
- Without `as`, only the **first segment** is bound (`import pkg.sub` binds `pkg`,
  the root module) — matching Python. With `as`, the alias refers to the full
  (sub)module.
- After import, the module's exported names are accessed via the module object
  (e.g. `io.print`, `json.load`, `pycp.exceptions.ValueError`).
- Resolution order for a dotted name: first try the full name everywhere a plain
  module name is tried (cwd / script dir / stdlib); only if all of them miss,
  import the parent (`a` of `a.b`) and look up member `b`, which must itself be a
  module. This is how native submodules such as `pycp.exceptions` are reachable.

## Process-level module cache

`ImportModule()` maintains a **process-level** cache keyed by module name. Module
names are unique per process, and the module search directory is process-level:
within one process, two runtimes sharing the same module name share the same
module object.

Cached modules are owned by `ImportCache` entries (`GC::RootHandle`: one strong
reference plus a GC root) inside the single `RuntimeContext`;
`ImportCache_Finalize()` clears the cache during `Pycp::Finalize()`, before
native extension handles are closed, releasing both the root and the reference
and invoking registered AOT module reset callbacks. Circular imports are
supported by publishing a module placeholder before executing its dependencies.
Only one Runtime is supported per process; see [thread-safety.md](thread-safety.md).

## from ... import

Import specific names from a module into the current scope:

```pycp
from io import print, input
from json import load, dump
from pycp.exceptions import ValueError
```

Multiple names are comma-separated, with an optional trailing comma. Dotted module
paths are allowed, as in `import`.

## Packages (module folders)

A package is a directory containing a manifest file named `package.mpycp` plus
submodule source files (`.pycp`). The manifest is itself a normal Pycp source file.

- Submodules are addressed by a dotted qualified name, e.g. `pkg.sub`. The dot is the
  module-name separator; internally it maps to directory levels.
- Run a package as a program: `pycp -m <dir>`. Import it as a library: `import <pkg>`.
  The intended role (program vs. library) can be declared in the manifest via
  `moduletools.as_program()` / `moduletools.as_library()`; if undeclared, `-m` treats
  it as a program, `import` as a library, and AOT as a library.
- The manifest can also declare the AOT diagnostics mode with
  `moduletools.aot_mode("debug"|"release")`, or via the `mode=` keyword on
  `as_program()` / `as_library()`. An explicit `pycp -m aot --mode=...` overrides
  the manifest; the default is `release`. See [aot.md](aot.md#diagnostics-modes).
- A package's program entry point is a top-level `func main(argv)` in the manifest;
  its return value is converted via `__integer__()` and used as the process exit code
  (`None` → `0`).
- Imports inside a package resolve **same-directory sibling modules first**: a
  submodule `pkg/sub.pycp` that writes `from util import x` binds `x` from
  `pkg/util.pycp`, even if an unrelated `util.pycp` exists in the current directory.
  Only modules that actually exist next to the importer are rewritten to `pkg.util`;
  builtin modules such as `io` and `pycp` keep their normal lookup.
- **AOT re-exports:** for compiled programs, an external `from pkg.sub import x`
  is rewritten to `from pkg import x`; the package root re-exports public names
  from its submodules (explicit `from sub import x` in the manifest takes
  precedence). Interpreted programs keep using dotted submodule imports
  unchanged.

## Role conflicts

- A module declared as a **program** cannot be `import`ed (ImportError). The
  rejection happens after the package manifest's top level has executed, because
  `as_program()` is itself a manifest statement.
- A module declared as a **library** cannot be executed with `-m` (RuntimeError).
- An AOT library that sets an executable name is an error.
- Pure-Pycp standard library packages currently include `aot` (program) and
  `argparse` (library).

## Lookup order (dynamic import)

`ImportModule()` only handles runtime dynamic imports: `.pycp` source, `.cpycp`
bytecode, module folders, and native shared libraries. It never searches for or
initializes statically linked modules. When a name is imported, the runtime
searches (first match wins):

1. Process-wide module cache (including modules published as placeholders while
   they are initializing).
2. Current working directory (`.pycp` source preferred over same-named `.so`).
3. The script's directory (skipped if it is `"."`).
4. The executable's `stdlib/` directory (source preferred).
5. Submodule fallback: import parent module `a` of `a.b`, then look up module
   member `b`.

## AOT static modules

AOT modules whose link kind is `static` (translated static modules and static
builtin extensions when linked with a static runtime) are resolved at compile
and link time. Generated code directly references `PycpModule_<name>` and calls
`InitStaticModule("name", &PycpModule_<name>)`, which shares the process-level
module cache, placeholder/cyclic-import handling, and failure rollback with the
dynamic path but performs no name lookup, `dlsym`, or filesystem probing.
Dynamic-library modules (shared translated modules, stdlib `.so`/`.dll`/`.dylib`)
continue to use `ImportModule()`.

A missing static symbol is a link error; there is no fallback from a failed
static module link to runtime dynamic search. Module initialization state is
represented by the cache entry: missing = uninitialized (after failure rollback,
retry is allowed), placeholder = initializing, finalized = initialized.

## Quirks

- Source `.pycp` is preferred over a same-named `.so` at each layer, so editing source
  takes effect without rebuilding the extension.
- A package's `__get_attribute__` / `__set_attribute__` / `__string__` hooks apply
  only to the package module.

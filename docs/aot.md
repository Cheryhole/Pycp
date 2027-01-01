# AOT compiler

`pycp -m aot` translates Pycp source modules into a CMake C++ project. The
current generator is AST-structured: it lowers each module directly from its AST
rather than translating bytecode instructions.

## Object-centric model

AOT-generated code is Object-centric: every Pycp language value remains a
`Pycp::Object` managed by the runtime. Integers, floats, strings, containers,
functions, classes, exceptions and operator results are never reduced to C++
native values for language-level operations. Arithmetic, comparison, bitwise
operations and calls are dispatched through the same ABI and runtime magic
method paths used by the VM.

The generated C++ is a readable organization layer. Runtime semantics stay in
`PycpABI`, `PycpInterop` and the runtime. The `Object` base class is not a smart
handle; ownership and borrowing are expressed by C++ handle types and by the
AOT support scope.

## Module initialization and imports

AOT module initialization is two-phase and transactional:

1. `GetOrCreateImportPlaceholder()` publishes the module object into the
   process-level import cache **before** executing dependency imports, so
   circular imports (`A -> B -> A`) resolve to the partially initialized module
   instead of recursing indefinitely.
2. Import statements are emitted at their original source positions; prescan
   only collects static dependency metadata for linking and reset registration.
3. An initialization guard calls `AbortImportPlaceholder()` on any exception,
   removing the cache entry (and its `GC::RootHandle` root/reference) before
   rethrowing.
4. Static module-call fast paths are only used when the bound name is neither
   locally shadowed nor rebound at module level; otherwise calls resolve
   dynamically through the current scope.

### Static vs dynamic module imports

- **Static translated modules and static builtin extensions:** the generated
  code declares `extern "C" Pycp::Module* PycpModule_<sanitized_name>();` and
  loads the module with
  `Pycp::InitStaticModule("name", &PycpModule_<name>)`. This directly invokes
  the statically linked initializer (no `ImportModule`, no registry lookup, no
  `dlsym`, no filesystem search) while still using the process-level cache,
  placeholder publishing, cyclic-import resolution, and failure rollback.
- **Shared translated modules and shared stdlib extensions:** the generated
  code continues to call `Pycp::ImportModule("name")`, which resolves and loads
  the dynamic library from the executable directory / `stdlib/` (or `.pycp` /
  `.cpycp` when running the interpreter).
- `__pycp_modules_reg.gen.cpp` is emitted only when there are non-entry static
  translated modules. It registers their `*_Reset` callbacks via
  `RegisterAotModuleReset()` for `ImportCache_Finalize()`; it is no longer a
  runtime lookup registry. Direct generated references to `PycpModule_<name>`
  pull the static archives into the link, and static translated modules are not
  linked to one another as CMake targets, so static circular imports can be
  linked without target cycles.
- Missing static symbols fail at link time; there is no fallback to runtime
  dynamic module search.

The static module initialization ABI is
`extern "C" Module* PycpModule_<name>()`. Whether to bump `PYCP_ABI_VERSION` for
this contract change is still pending; old generated projects that imported
static modules through the removed runtime registry must be regenerated.

The emitter tracks structured expression results (`code`, `ownership`,
`category`, `line`), using ownership to decide when a borrowed expression must
be retained into the AOT scope and marking short-circuit operators as control
flow.

> **Supported configuration:** the default shared AOT build is the supported
> path. Explicit `--compile-runtime=static` builds are best-effort.

```sh
pycp -m aot main.pycp build/main
pycp -m aot main.pycp build/main --compile-modules=static --compile-runtime=static
pycp -m aot main.pycp build/main --show-imports
pycp -m aot --help
```

## Generated project

The output directory contains:

- `__pycp_main.gen.cpp` — entry module initializer and native program entry;
- `<module>.gen.cpp` — one translation unit per source module;
- `__pycp_modules_reg.gen.cpp` — reset-callback registration stub for static
  translated modules (emitted only when such dependencies exist);
- `CMakeLists.txt` — build definition.

Functions use `Extension::CompileArgs` wrappers, literals live in a per-module
constant pool, module access uses `GetAttr` + `Pycp::Call`, closures use
`FrameContext`, and classes reuse the runtime `Class` / `Instance` /
`BoundMethod` objects.

## Options

- positional `entry` — `.pycp` file, module folder, or package name;
- positional `out_dir` — output directory (default: entry basename);
- `--compile-runtime=shared|static`;
- `--compile-modules=shared|static`;
- `--compile-module <name>=shared|static` (repeatable);
  the legacy form `--compile-module:<name>=...` is also accepted;
- `--show-imports` — print the import/kind manifest;
- `--aot-direct-calls=on|off`, `--aot-static-import=on|off` — compatibility
  switches;
- `--mode=release|debug` — diagnostics mode (default `release`);
- `-h` / `--help`.

## Diagnostics modes

AOT output defaults to **`release`**. In release mode, uncaught errors and
`try!` output only the exception type and message, for example
`ValueError: bad input`. No traceback, file path, line number, source snippet,
or caret is printed.

`debug` emits full Python-style tracebacks — `File "<path>", line <N>, in
<func>` — and the same file/line information on `NameError`. Both modes keep
the same error type, message, exit code, and non-diagnostic behaviour.

```sh
pycp -m aot main.pycp build/main                    # release (default)
pycp -m aot main.pycp build/main --mode=debug       # full diagnostics
```

When the entry is a package, its `package.mpycp` manifest may declare the mode:

```pycp
import moduletools

moduletools.as_program()
moduletools.aot_mode("debug")          // or as_program(mode = "debug")
```

Only `debug` and `release` are accepted; an invalid value is a manifest
configuration error. An explicit `--mode` on the command line overrides the
manifest declaration; when neither is present, the mode is `release`. The
generated `CMakeLists.txt` records the chosen mode in a comment, and `debug`
projects additionally define `PYCP_AOT_DEBUG=1` and default to a `Debug` build
type.

## Package roles

`aot` is a program package (`moduletools.as_program()`). Run it with
`pycp -m aot`; importing it with `import aot` is rejected. Library packages
(`as_library()`) are the opposite: they can be imported but cannot be run with
`-m`.

## FixedList literals

`#[...]` lowers like `[...]` plus a conversion: the generator emits a
temporary `Pycp::List`, appends each element in order, then calls
`Pycp::Call(g_pycp, "FixedList", tmp)` to obtain the immutable sequence. No new
runtime API or bytecode is involved. `g_pycp` is initialised by the module
initialiser, so source files need no explicit `import pycp`.

## f-strings

`f"..."` literals are lowered exactly like the interpreter lowers them: to a
`StringStream` construction, one `__left_shift__` (`<<`) per fragment, and a
final `str()`.

```cpp
Pycp::Object* t0 = __scope.own(Pycp::Call(pycp_mod__24fstr_sstream, "StringStream"));
(void)__scope.own(Pycp::LShift(t0, __scope.retain(g_c[2])));   // 文本片段（常量池）
(void)__scope.own(Pycp::LShift(t0, <expr>));                   // 插值表达式
__scope.own(Pycp::Call(t0, "str"))                             // 表达式结果
```

- Fragments with no interpolation (`f""`, `f"plain"`) fold into one ordinary
  string constant, so no stream is created at run time.
- The generator detects `FStringLiteral` during its module prescan and registers
  `sstream` as a hidden import binding (`"$fstr_sstream"`), which is emitted like
  any other module import (`static Pycp::Module*` + `ImportModule` + null check).
  The `$` prefix cannot appear in Pycp identifiers, so the binding is invisible to
  user code and source files need no `import sstream`.
- Fragment expressions are part of the AST exposed by the `ast` module
  (`FStringLiteral` / `FStringPart`), so `symbols.pycp`'s use/free-variable
  walkers see names inside `{...}`; closures therefore capture them correctly.

## Statements, classes and function symbols

- Module-level `obj.attr = v` / `obj[i] = v` lower to `Pycp::SetAttr` /
  `Pycp::SetItem` inside the module initialiser, exactly like the same statement
  inside a function. Operands are evaluated in interpreter order — attribute:
  base → value, index: base → index → value — so side effects observed by a
  generated binary match the interpreter.
- Every class is registered once during the module prescan (`ctx["class_index"]`),
  so each class yields one `make_class_N` and at most one `__init_defaults__`.
  Member defaults (`x = expr`) are emitted as that implicit method and are
  evaluated per instantiation, before `__initialize__`, matching the runtime's
  `Class::instantiate`.
- `pycp_fn_N` numbers come from a single monotonic allocator
  (`alloc_fn_idx`) shared by module functions, class methods, closures and the
  implicit `__init_defaults__`. Mixing independent "count of what has been
  emitted" formulas used to hand the same number to a closure and a class
  default method, producing `redefinition of 'pycp_fn_N'`.

## Loops and `break <value>`

`loop { }` is an expression, so the generator lowers it to a value slot plus a
native `while (true)` loop:

```cpp
Pycp::Object* t3 = Pycp::None::instance;   // 值槽：借用 None 单例
while (true) {
    /* body：带值 break 先写槽再 break */
    // break <expr>  ->  t3 = __scope.retain(<expr>); break;
    // break         ->  break;
}
// 表达式值
__scope.retain(t3)
```

A per-function loop stack records which enclosing loop a `break` belongs to, so
nested `loop { }` / `loop if` / `for` each write (or do not write) their own slot
and C++ `break` keeps targeting the innermost loop, matching the interpreter.
Function bodies (including closures and methods) reset that stack, so a `break`
inside a nested function never binds to an outer loop — same rule as the VM.

The codegen-side `break` / `continue` rules still apply to AOT: generation first
runs `bytecode.load_set` (which compiles every module to read its imports), so
`break`/`continue` outside a loop or `break <value>` inside `loop if` / `for`
abort generation with the same diagnostic as the interpreter instead of
producing wrong code. The emitter additionally asserts the same invariant, so a
future change that skips that compile step cannot silently emit a stray
`break`.

## Validation

The unified suite (`tests/run.sh`) verifies that AOT projects can be generated,
configured, built, and run. It does not require VM/AOT output equality.

For semantic work, `tests/fixtures/object_centric/run.sh` is an opt-in check that
generates, builds and runs a dedicated fixture, then compares interpreter and
AOT stdout/stderr. It covers short-circuit `and` / `or`, `elif` condition
evaluation, arithmetic, comparisons and bitwise operators.

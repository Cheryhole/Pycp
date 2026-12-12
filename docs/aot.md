# AOT compiler

`pycp -m aot` translates Pycp source modules into a CMake C++ project. The
current generator is AST-structured: it lowers each module directly from its AST
rather than translating bytecode instructions.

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

- `__pycp_main.gen.cpp` — module registry and native program entry;
- `<module>.gen.cpp` — one translation unit per source module;
- `__pycp_modules_reg.gen.cpp` — registration stub that pulls statically linked
  module archives into the executable;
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
- `-h` / `--help`.

## Package roles

`aot` is a program package (`moduletools.as_program()`). Run it with
`pycp -m aot`; importing it with `import aot` is rejected. Library packages
(`as_library()`) are the opposite: they can be imported but cannot be run with
`-m`.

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
configured, built, and run. It does not compare VM and AOT output byte-for-byte.
See [testing.md](testing.md).

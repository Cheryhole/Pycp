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

## Known limitation

`loop { break value }` expression values are not lowered correctly by the
current generator. This is documented here rather than hidden.

## Validation

The unified suite (`tests/run.sh`) verifies that AOT projects can be generated,
configured, built, and run. It does not compare VM and AOT output byte-for-byte.
See [testing.md](testing.md).

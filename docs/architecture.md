# Architecture

Pycp is a C++17 implementation with a Python-like frontend and a stack-based VM.

## Components

| Layer | Directory | Responsibility |
| --- | --- | --- |
| Lexer / parser | `src/parser` | Tokens, AST, diagnostics source locations |
| Codegen | `src/codegen` | AST to bytecode, constants, scopes, line tables |
| Object model | `src/object` | Types, GC, reference counting, magic methods |
| Bytecode | `src/bytecode` | Instruction encoding, `.cpycp` serialization |
| VM | `src/vm` | Execution frames, value stack, exception propagation |
| ABI | `src/abi` | C++ ABI, C API, native extension loading, AOT support |
| Loader | `src/loader` | Module and package resolution |
| Stdlib | `src/stdlib` | Native modules and pure-Pycp packages |
| Main | `src/main` | CLI and REPL |

## Object model

- `Object` owns refcount/GC header fields.
- Strong references are known to `foreach_ref()`; every subclass must call the
  base implementation and enumerate all owned children.
- `Owned` return values transfer one reference to the caller.
- `Borrowed` return values remain owned by another object.
- GC is mark-sweep over strong references; RC is the primary reclamation path.

## Execution

`BytecodeFunction::invoke` binds arguments via the extension ABI, then
`VM::execute` runs the `CodeObject`. `StackCleanup`, `OwnedArg`, and `FrameGuard`
provide RAII cleanup. `ReleaseFrame()` preserves names captured by closures.

## Native boundary

- `PycpABI.hpp` is the stable C++ ABI.
- `PycpCApi.h/.cpp` is the C ABI; all fallible calls return `Pycp_Result`.
- `PycpCApiCpp.hpp` is the C++ RAII wrapper used by generated code.
- Exceptions never cross `extern "C"`.

## AOT

`pycp -m aot` parses source to AST and emits structured C++. Generated projects
use a per-module constant pool, `Pycp::OwnedScope`, `FrameContext`, and native
`Class` / `Instance` objects. Static modules are registered through an emitted
registration stub. See [aot.md](aot.md).

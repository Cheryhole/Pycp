# C API and ABI

`src/abi/PycpCApi.h` is the stable C-compatible boundary for FFI and generated
code. `src/abi/PycpABI.hpp` is the C++ ABI used by the runtime and AOT support
header.

The surface is layered:

| Layer | Files | Role |
| --- | --- | --- |
| C ABI | `PycpCApi.h/.cpp` | Stable opaque handles, fixed-width types, explicit release |
| C++ interop API | `PycpInterop.hpp`, `PycpCApiCpp.hpp`, `PycpScope.hpp` | `Owned` / `Ref`, RAII helpers, module proxies |
| Internal Runtime | `src/object`, `src/vm`, `src/loader` | `Object`, GC, VM, environment — not a stable public ABI |

Do not expose `std::string`, `std::vector` or template layouts across the C ABI.

## Ownership model

- Arguments to `PycpCAPI_*` functions are **borrowed**.
- Returned `Pycp_Result.value` is **owned**: release it with
  `PycpCAPI_Discard` or `PycpCAPI_Decref`.
- `PycpCApiCpp.hpp` wraps results in RAII `Pycp::Capi::Handle` and rethrows matching
  Pycp exceptions for generated C++.

```c
Pycp_Result r = PycpCAPI_Integer(7);
if (PycpCAPI_IsOk(&r)) {
    Pycp_Result sum = PycpCAPI_Add(r.value, other);
    PycpCAPI_Discard(&sum);
}
PycpCAPI_Discard(&r);
```

C++ exceptions are caught at the C boundary and converted to `Pycp_Result`
status plus fixed-size error fields; they never cross `extern "C"`.

## Groups

- Values and conversions: `Integer`, `Float`, `String`, `Boolean`, `List`, `Map`,
  type checks and conversions.
- Operators: `Add`, `Sub`, `Mul`, `Div`, `Pow`, `LShift`, `RShift`, `BitOr`,
  `BitXor`, `BitAnd`, `Compare`, `Contains`, `Not`.
- Calls and attributes: `Call`, `CallKw`, `GetAttr`, `SetAttr`.
- Modules: `ImportModule` (dynamic import only), `SetModuleSearchDir`,
  `InitStaticModule` (direct static-module initialization with cache/placeholder
  semantics), `RegisterAotModuleReset`, `GetOrCreateImportPlaceholder`,
  `FinalizeImportPlaceholder`, `AbortImportPlaceholder`,
  `ImportCache_Finalize`.
- GC / environment: `PycpCAPI_GC_*` and `PycpCAPI_Env_*`.

`ModuleRef::clear_local_cache()` clears only that proxy's local pointer; it does
not invalidate the process-level module cache or hot-swap modules.

`PYCP_*` symbols remain for link compatibility; `PycpCAPI_*` is the preferred
entry point for new code.

## C++ ABI namespaces

- `Pycp::GC::{Track,Untrack,AddRoot,RemoveRoot,Collect,LiveCount}`
- `Pycp::Env::{New,Free,Lookup,Store,KeepNamesOfCodeObject,KeepNames,ReleaseFrame}`

Old C++ names such as `Pycp::GC_AddRoot` and `Pycp::Environment_Lookup` were
removed; do not use them in new extensions.

## ABI version

`Pycp::PYCP_ABI_VERSION` in `object/PycpConfig.hpp` is the compatibility marker
for generated code and C++ embeddings. Increment it when exported function
signatures, object-lifetime contracts, or helper entry points used by generated
code change. Pure runtime bug fixes do not change it.

`PYCP_ABI_VERSION = 1` records the current single contract (see the repo-root
`ABI_CONTRACT.md`): generated static AOT code references `PycpModule_<name>`
directly and initializes it through `InitStaticModule`; `RegisterAotModuleReset`
handles lifecycle resets only; `ImportModule` performs dynamic imports and never
discovers statically linked modules. Old compatibility layers (`PYCP_*` legacy C
symbols, `RegisterAotModule`, `LoadLinkedModule`, `LoadNativeModule`) have been
removed; regenerate older AOT projects.

Installed packages provide `find_package(Pycp)` and the imported target
`Pycp::Runtime`.

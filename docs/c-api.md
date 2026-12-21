# C API and ABI

`src/abi/PycpCApi.h` is the stable C-compatible boundary for FFI and generated
code. `src/abi/PycpABI.hpp` is the C++ ABI used by the runtime and AOT support
header.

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
- GC / environment: `PycpCAPI_GC_*` and `PycpCAPI_Env_*`.

`PYCP_*` symbols remain for link compatibility; `PycpCAPI_*` is the preferred
entry point for new code.

## C++ ABI namespaces

- `Pycp::GC::{Track,Untrack,AddRoot,RemoveRoot,Collect,LiveCount}`
- `Pycp::Env::{New,Free,Lookup,Store,KeepNamesOfCodeObject,KeepNames,ReleaseFrame}`

Old C++ names such as `Pycp::GC_AddRoot` and `Pycp::Environment_Lookup` were
removed; do not use them in new extensions.

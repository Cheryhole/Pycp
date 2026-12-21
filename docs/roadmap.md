# Pycp roadmap

Status: `Open` / `Fixed` (implemented, awaiting full verification) / `Verified` (tests run).

| Item | Status | Verification |
| --- | --- | --- |
| Map view deletion and method semantics | Verified | `tests/cases/map_view.pycp` |
| `foreach_ref()` strong-reference coverage | Verified | `tests/cases/gc_selftest.cpp` |
| Map view `clear` / method deletion semantics | Verified | `tests/cases/map_view.pycp` |
| VM unhandled-exception stack cleanup | Verified | `tests/cases/exception_safety.pycp` |
| Finalize reentrancy guard | Verified | `tests/cases/gc_selftest.cpp` |
| Module AST RAII | Verified | `tests/cases/bytecode_selftest.cpp` |
| Attribute-hook temporary RAII | Verified | `OwnedObject` usage and tests |
| Decimal/Float semantics | Verified | `tests/cases/numeric_semantics.pycp` |
| Assertive unified tests | Verified | `tests/run.sh` |
| GitHub Actions CI | Verified | `.github/workflows/ci.yml` |
| Class attribute reads are Owned | Verified | `tests/cases/gc_selftest.cpp` |
| Map view Owned queries and cache invalidation | Verified | `tests/cases/gc_selftest.cpp` |
| VM frame RAII guard | Verified | `tests/cases/frame_raii.pycp` |
| Coding style / ownership contract docs | Fixed | `docs/coding-style.md` |
| `.clang-format` + low-noise quality targets | Fixed | `format-check`, `clang-tidy-check` |
| CAPI wrapper header naming | Fixed | `abi/PycpCApiCpp.hpp` |
| Internal helper and member naming | Fixed | build + `tests/run.sh` |

Historical reviews are kept under [docs/audits](audits/). The full static review that motivated this roadmap is [features.md](../features.md); verified items should be read as implementation status, not as a promise from the review text.

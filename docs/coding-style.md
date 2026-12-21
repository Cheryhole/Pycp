# Coding style

## Naming

| Category | Convention | Example |
| --- | --- | --- |
| Private member | `snake_case_` | `refcount_`, `gc_flags_` |
| Local / parameter | `snake_case` | `member_it`, `owner_map` |
| File/thread global | `g_snake_case` | `g_internal_access_depth` |
| Stable public ABI | `PascalCase` | `GetAttr`, `ReleaseFrame` |
| Internal C++ helper | `snake_case` | `get_name_attribute` |
| Pycp magic method | `__name__` | `__addition__`, `__get_item__` |

Do not rename magic methods or stable ABI names for visual consistency alone.

## Ownership contract

Every function that returns an `Object*` must document one of these contracts:

| Contract | Meaning | Caller responsibility |
| --- | --- | --- |
| Owned | Returned reference is owned by caller | `Decref()` or transfer ownership |
| Borrowed | Reference is owned elsewhere | Do not `Decref()`; `Incref()` before retaining |
| Nullable Owned | May be `nullptr`; otherwise Owned | Handle null, then treat as Owned |
| Nullable Borrowed | May be `nullptr`; otherwise Borrowed | Handle null, then treat as Borrowed |

Prefer RAII (`OwnedObject`, `OwnedArgsGuard`, `std::unique_ptr`) for complex
control flow. Do not replace the Pycp object model with `std::shared_ptr`.

## Cache lifetimes

For cached views such as `Map::view_cache_`, a Borrowed result is valid only
until the next query, cache invalidation, or view destruction. APIs that need
cross-call lifetime must return Owned snapshots (`lookup_owned`, `entries_owned`).

Every operation that changes a view's mapping must call `clear_view_cache()`
after it no longer needs Borrowed pointers from the current operation.

## Exception safety

- Frames use RAII (`FrameGuard`) so non-Pycp C++ exceptions also release
  non-captured local slots.
- Value stacks use `StackCleanup`.
- Popped operands use `OwnedArg` until ownership is transferred.
- Prefer automatic cleanup over duplicated explicit paths.

## Formatting

`.clang-format` is the source of truth. `format-check` verifies `src/object/`
without rewriting files. `clang-tidy-check` is a low-noise, non-mutating target
for the same directory. Both targets skip cleanly when tools are unavailable.

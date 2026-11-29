# Performance

## Benchmark method

The historical benchmark suite is not part of the unified `tests/run.sh` suite.
The numbers below were recorded with a temporary benchmark harness that ran each
fixture multiple times and reported the median wall-clock time. They are kept as
design guidance, not as a currently runnable regression target.

Fixtures:

| Fixture | What it stresses |
|---|---|
| `int_arith` | integer boxing, `Add` / `Mul` virtual dispatch |
| `string_concat` | `sstream` append / `String` allocation |
| `recursion` | function calls, `Environment` allocation, integer ops |
| `iteration` | `__iterator__` / `__next__`, element access |
| `attr_call` | `GetAttr`, `BoundMethod`, `Call` |

## Measured results (2026-11-16)

```
                   before -> after     speedup
attr_call          412 ms -> 412 ms     1.00x
int_arith         1314 ms -> 1214 ms     1.08x
iteration         1213 ms -> 1214 ms     1.00x
recursion          413 ms -> 312 ms     1.32x
string_concat      312 ms -> 312 ms     1.00x
```

Interpretation:

- The gains come from **exact-Integer fast paths** in `Pycp::Add/Sub/Mul/Div`
  and integer-pool hits; recursion benefits most because it is dominated by
  small-integer arithmetic and call frames.
- Pathological cases (attribute access, iteration, string concatenation) are
  unchanged: their cost is in hashing / virtual dispatch / allocation, which
  this round did not remove.
- Enlarging the small-integer pool alone produced **no measurable gain** for
  these fixtures — most intermediate results are outside `[0, 256]`. It is kept
  because it is semantically free and helps small-value-heavy programs.
- `Decref`'s `g_tracked.count()` hash lookup was **not** removed: it is a
  safety guard against dangling pointers after mark-sweep collection, and
  replacing it with an in-object flag would turn that guard into a
  use-after-free. A `TRACKED` bit is maintained in `GC::Track`/`GC::Untrack` for
  future work but is deliberately unused in `Decref`.

No order-of-magnitude improvement is claimed. The CAPI layer adds one
`extern "C"` hop for AOT-generated code; across a shared library the
compiler generally cannot inline it, which offsets part of the object-model
gain. This is intentional — the CAPI buys a stable ABI and exception safety,
not raw speed.

## Reproducing

Build first (`cmake --build build && cmake --build build --target pycp-dist`),
then run the bench script from the repository root. Keep `REPS` at 5 or higher;
single-run timings are noisy on shared machines.

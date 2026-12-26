# Thread safety

**Pycp is a single-threaded runtime.** This is a deliberate contract, not an
oversight.

## What is not thread-safe

The following are process-global or shared mutable state with no locking:

- reference counts (`Object::refcount`) and GC flags;
- the GC object table (`g_tracked`) and explicit root table (`g_roots`);
- `GC::Collect()` (mark / trial-deletion / sweep) and `Initialize()`/`Finalize()`;
- module caches and the import registry (`ImportModule`, `RuntimeContext` /
  `ImportCache` in `src/abi/PycpABI.cpp`, `module_cache_`, `bc_owner_`,
  native extension handles);
- `Pycp::SetArgv`/`GetArgv` and other process-wide hooks (source compiler,
  executor, parser, module-set loader);
- interpreter/VM state, the REPL, and AOT-generated module globals
  (`g_module`, `g_c` constant arrays).

`RuntimeContext` is a single-Runtime seam that collects the process-level import
cache, AOT module registry (with reset callbacks) and script search directory;
it deliberately does **not** lock individual containers or provide isolated
multi-Runtime instances.

Do **not**:

- create, use, or release objects from more than one thread;
- run two `pycp` VMs concurrently in one process;
- call `Pycp::GC::Collect()` while another thread touches objects;
- share `Scope` / module / function / class objects across threads.

## C API

`PycpCAPI_*` / `PYCP_*` follow the same rule:

- call `Pycp::Initialize()` once on the thread (or before spawning work) and
  `Pycp::Finalize()` only after all objects and roots are released;
- every `Pycp_Result` handle and every `Pycp::Object*` must stay on the thread
  that created it;
- `Pycp::GC::AddRoot` / `RemoveRoot` are reference-counted root registrations
  (adding twice requires removing twice) but are **not** ownership: they do not
  increment the object's reference count. The caller must keep an `Owned`
  reference alive while the root is registered. For C++ code needing an
  owning strong root, use the move-only RAII `Pycp::GC::RootHandle` (constructor
  increments the refcount and registers the root; destructor unregisters and
  decrements; multiple handles may root the same object independently).

## GC re-entrancy (single thread)

`Pycp::GC::Collect()` is guarded by a single-thread phase state
(`Pycp::GC::Phase` / `PhaseGuard`): if a call happens while another `Collect()`
or `Finalize()` is already in progress, it returns immediately instead of
recursively sweeping. This prevents destructors, callbacks or extension teardown
from re-entering mark/sweep while the object graph is being modified. It is a
recursion guard, **not** a thread lock; the runtime remains single-threaded.
`Finalize()` uses a runtime lifecycle state machine (`Uninitialized` /
`Initializing` / `Initialized` / `Finalizing`) and refuses to start when GC is
not idle, so recursive/concurrent teardown cannot leave the runtime marked
initialized with partially cleared caches. It performs its normal pre-teardown
`Collect()` first, then holds the `Finalizing` phase for the rest of teardown.

Temporary argument containers follow the same RAII rule: `Extension::MakeArgs()`
returns an owned `FixedList` and `Extension::EmptyArgs()` is a borrowed
permanent singleton. `Extension::OwnedArgsGuard` (and the VM's local
`OwnedArg`/`RefVec`) release owned containers on both normal return and
exception unwinding; callees such as `Instance::invoke_call()` do not adopt the
argument list.

## Parser

The Flex/Bison generated parser still uses process-global state. Parse entry
points (`parse`, `parsef`, `parse_statement`, `parse_text`) serialize access with
a mutex, reset lexical state, save/restore source path, line number, error flags
and error count, and explicitly **reject nested parser invocation** rather than
resetting an outer parse's scanner state. A full Bison-pure / Flex-reentrant
migration is future work; hosts must not expect nested/parallel parse isolation.

## Future work

Supporting multiple threads safely would require a coherent design covering
atomic reference counts, a concurrent-safe GC/root table, module cache locking,
and per-thread interpreter state. Adding partial locks to individual containers
is intentionally not done; it would give a false impression of safety.

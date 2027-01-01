# REPL

Running `pycp` without an input file starts the interactive interpreter:

```text
Pycp 1.0.1 interactive mode. Press Ctrl-D to leave.
>>> 1 + 2
3
```

## Behavior

- Each submitted statement is compiled and executed immediately.
- Dynamic modules are looked up in the module cache, current directory, script
  directory, then `<exe>/stdlib`; AOT static modules are initialized directly.
- `import` binds a module in the current REPL scope; program packages cannot be
  imported, and library packages cannot be run with `-m`.
- Diagnostics use the standard Python-like source/line/caret form when source is
  available; see [diagnostics.md](diagnostics.md).

## REPL vs scripts

REPL state persists between submissions. In a script, top-level statements are
compiled as one module. Both use the same parser, bytecode compiler, and VM;
there is no separate REPL language.

Use `pycp script.pycp` or `pycp script.cpycp` for non-interactive execution; use
`-c` / `-b` to compile `.pycp` to `.cpycp` bytecode.

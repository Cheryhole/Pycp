# argparse

Pure-Pycp command-line parser, modelled on Python's `argparse` core subset.
Import it as a library package:

```pycp
import argparse
import io

let p = argparse.ArgumentParser("demo", "demo parser")
p.add_argument("name")
p.add_argument("out_dir", nargs = "?", default = "out")
p.add_argument("--count", type = "int", default = 1)
p.add_argument("--verbose", action = "store_true")
p.add_argument("--tag", action = "append")
p.add_argument("--mode", choices = ["fast", "safe"], default = "fast")

let args = p.parse_args(["alice", "--count", "3", "--verbose", "--tag", "a"])
if args == None {
	return p.exit_status
}
io.print(args["name"], args["count"], args["verbose"], args["tag"])
```

## API

| Call | Effect |
| --- | --- |
| `ArgumentParser(prog, description, add_help)` | create a parser (`-h/--help` enabled by default) |
| `add_argument(...)` | add a positional or optional argument |
| `parse_args(argv)` | parse an argv list **without** the program name; unknown args are errors |
| `parse_known_args(argv)` | return `{"args": Map, "unknown": List}` |
| `print_help()` | print usage and argument help |
| `exit_status` | `0` after help, `2` after a parse error |

### Supported argument options

- `action`: `store` (default), `store_true`, `store_false`, `count`, `append`
- `type`: `str` (default), `int`, `float`
- `default`, `required`, `choices`, `help`, `dest`, `metavar`
- `nargs`: `"?"` for an optional positional

Optional arguments accept both `--count 3` and `--count=3`; `--` stops option
parsing. Short options such as `-v` and `-h` are supported.

## Errors and help

Internally the parser uses native `String` methods (`length`, `substr`,
`startswith`, `is_int`, `is_float`, `replace`, `join`) and native container
operations (`lst.copy()`, `v in lst`, `k in m.keys()`); no private helper
methods are exposed.

Pycp has no `raise` keyword and no `SystemExit` type; it uses `throw` and
`pycp.exceptions`. The parser still signals help/errors through its return value
and `exit_status`:

- help (`-h/--help`): prints help, returns `None`, sets `exit_status = 0`
- parse error: prints usage + error to stderr, returns `None`, sets
  `exit_status = 2`

Callers should check `args == None` and return `parser.exit_status`.

## Not supported

`subparsers`, mutually exclusive groups, option abbreviation, complex `nargs`
(`*`, `+`, fixed counts), custom actions and custom formatters.

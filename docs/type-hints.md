# Type hints

Pycp supports Python-style type annotations, but they are **comments only**:

- annotations are stored in the AST;
- they are never evaluated;
- no runtime type check or conversion is performed;
- no bytecode or AOT instruction is emitted for an annotation.

```pycp
let x: Integer = 1
let name: "MyClass" = MyClass()
let unused: Integer     // bound to the default Object instance

func add(a: Integer, b: Integer = 2) -> Integer {
    return a + b
}

class Box {
    value: Integer

    func __initialize__(self) {
        self.value = 5
    }
}
```

## Accepted annotation forms

| Form | Example |
| --- | --- |
| Name | `let x: Integer = 1`, `let x: MyClass` |
| Dotted name | `let x: typehints.List`, `let x: pycp.Boolean` |
| String | `let x: "MyClass"`, `let x: "Integer | None"` |
| Ellipsis | `let x: ...` |
| Subscript | `let x: typehints.List["String"]`, `let x: Union["Integer", "String"]` |
| Union | `let x: Integer | None`, `let x: a | b` |

`None` is a valid type name without quotes. Use concrete Pycp type names where
possible:

```pycp
import pycp
from pycp import String, Integer

let count: Integer = 0
let name: String = "demo"
let flag: pycp.Boolean = True
let maybe: Map | None = None
```

Union annotations use the same `|` token as runtime bitwise-or, but are stored
only as AST metadata (`TypeHintKind::Union`) and never evaluated.

Annotations are accepted on:

- `let` declarations (`let x: T = value`, `let x: T`);
- function parameters, including `*args` / `**kwargs`;
- function return types (`-> T`);
- class members (`value: T`, `value: T = value`).

A bare `x: T` is **not** a statement — declaring a variable always needs `let`.

`=>` remains the match-branch arrow; `->` is only a return-type marker.

## Ellipsis

`...` is a literal token and a runtime singleton distinct from `None`:

```pycp
import io
import pycp

io.print(...)                // Ellipsis
io.print(... == pycp.Ellipsis) // True
```

In an annotation position, `...` is just a placeholder and emits no instruction.

## `typehints` library

`typehints` is a pure-Pycp library that provides conventional names for
annotations:

```pycp
import typehints

let value: typehints.List["int"]
let other: typehints.Optional["MyClass"]
```

Available names include `Any`, `NoReturn`, `NoneType`, `Ellipsis`, `List`,
`Dict`, `Set`, `Tuple`, `Optional`, `Union`, `Literal`, `Callable`, `Iterable`,
`Iterator`, `Mapping`, `Sequence`, `Protocol`, `TypeVar`, and `Generic`.

These objects produce readable strings such as `List[int]` for
`typehints.List["int"]`. They do **not** validate values or implement static
type checking.

## AST visibility

`ast.parse` / `ast.dump` expose annotations as `TypeHint` nodes and declarations as
`LetStatement` nodes (`name`, `type_hint`, `value`). Parameters gain `type_hint`,
functions gain `return_type_hint`, and class members gain `type_hint`. Codegen and
AOT ignore these fields except when `...` is used as a literal expression.

See [parameters.md](parameters.md) and [functions.md](functions.md) for the
surrounding syntax.

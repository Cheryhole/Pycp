# Type hints

Pycp supports Python-style type annotations, but they are **comments only**:

- annotations are stored in the AST;
- they are never evaluated;
- no runtime type check or conversion is performed;
- no bytecode or AOT instruction is emitted for an annotation.

```pycp
x: Integer = 1
name: "MyClass" = MyClass()
unused: Integer     // no runtime binding is created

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
| Name | `x: Integer`, `x: MyClass` |
| Dotted name | `x: typehints.List`, `x: pycp.Boolean` |
| String | `x: "MyClass"`, `x: "Integer | None"` |
| Ellipsis | `x: ...` |
| Subscript | `x: typehints.List["String"]`, `x: Union["Integer", "String"]` |
| Union | `x: Integer | None`, `x: a | b` |

`None` is a valid type name without quotes. Use concrete Pycp type names where
possible:

```pycp
import pycp
from pycp import String, Integer

count: Integer = 0
name: String = "demo"
flag: pycp.Boolean = True
maybe: Map | None = None
```

Union annotations use the same `|` token as runtime bitwise-or, but are stored
only as AST metadata (`TypeHintKind::Union`) and never evaluated.

Annotations are accepted on:

- variable assignments (`x: T = value`) and declarations (`x: T`);
- function parameters, including `*args` / `**kwargs`;
- function return types (`-> T`);
- class members (`value: T`, `value: T = value`).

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

value: typehints.List["int"]
other: typehints.Optional["MyClass"]
```

Available names include `Any`, `NoReturn`, `NoneType`, `Ellipsis`, `List`,
`Dict`, `Set`, `Tuple`, `Optional`, `Union`, `Literal`, `Callable`, `Iterable`,
`Iterator`, `Mapping`, `Sequence`, `Protocol`, `TypeVar`, and `Generic`.

These objects produce readable strings such as `List[int]` for
`typehints.List["int"]`. They do **not** validate values or implement static
type checking.

## AST visibility

`ast.parse` / `ast.dump` expose annotations as `TypeHint` nodes. Parameters gain
`type_hint`, functions gain `return_type_hint`, and assignments / members gain
`type_hint`. Codegen and AOT ignore these fields except when `...` is used as a
literal expression.

See [parameters.md](parameters.md) and [functions.md](functions.md) for the
surrounding syntax.

# panasm

A modern assembler for a legacy CPU: the National Semiconductor NS32000 family, in National's own
assembly syntax.

```sh
uv tool install panasm
```

| Page | Contents |
|---|---|
| [Using panasm](usage.md) | The command line, diagnostics, and running programs under Acorn's Pandora |
| [The assembly language](syntax.md) | Every directive, operand and expression |
| [Examples](examples.md) | Programs for an Acorn 32016, under Pandora and Panos |
| [Sources](sources.md) | Where the instruction data comes from, and how it was checked |

To learn the processor itself, read the [NS32000 Guide](https://rob-smallshire.github.io/ns32000-guide/).

The source is on [GitHub](https://github.com/rob-smallshire/panasm), under the MIT licence.

```{toctree}
:hidden:
usage
syntax
examples
sources
```

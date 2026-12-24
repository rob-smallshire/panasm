# Examples

These run on an Acorn 32016 second processor: `panos-hello.s` under Panos, and the others under its Pandora ROM. They aren't installed with panasm,
so save them from here: put `pandora.inc` in the same directory as the programs.

## hello.s

{download}`Download hello.s <../examples/hello.s>`

```{literalinclude} ../examples/hello.s
```

## count.s

{download}`Download count.s <../examples/count.s>`

```{literalinclude} ../examples/count.s
```

## pandora.inc

Names for Pandora's system calls. {download}`Download pandora.inc <../examples/pandora.inc>`

```{literalinclude} ../examples/pandora.inc
```

## panos-hello.s

An object module that calls Acorn's C library, to be linked in Panos (see
[Using panasm](usage.md#object-modules-for-panos)).
{download}`Download panos-hello.s <../examples/panos-hello.s>`

```{literalinclude} ../examples/panos-hello.s
```

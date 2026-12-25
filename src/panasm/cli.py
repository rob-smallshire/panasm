"""The panasm command line."""
from __future__ import annotations

import sys
from datetime import datetime
from pathlib import Path

import click

from panasm import __version__, isa
from panasm.assembler import MAX_NUMBER, MIN_NUMBER, OUTPUT_FORMATS, Assembler, K
from panasm.diagnostics import DiagnosticSink, render, render_summary
from panasm.output import (acorn_name_problem, check_disc, is_dfs_image, parse_address, read_program, write_binary,
                           write_disc, write_inf, write_listing, write_zip)


class AddressType(click.ParamType):
    name = "address"

    def convert(self, value, param, ctx):
        if isinstance(value, int):
            return value
        try:
            return parse_address(value)
        except ValueError as exc:
            self.fail(str(exc), param, ctx)


ADDRESS = AddressType()
AOF_DATE_FORMAT = "%Y-%m-%d %H:%M:%S"


def _parse_timestamp(ctx, param, value: str | None) -> str:
    if value is None:
        return ""
    if value.lower() == "now":
        return datetime.now().strftime(AOF_DATE_FORMAT)
    try:
        return datetime.strptime(value, AOF_DATE_FORMAT).strftime(AOF_DATE_FORMAT)
    except ValueError:
        raise click.BadParameter(f"'{value}' is neither 'now' nor a time written as 2026-12-31 23:59:59") from None


def _position(diagnostic):
    """Sort key: diagnostics in source order, those without a location last."""
    span = diagnostic.span
    if span is None:
        return (1, "", 0, 0)
    return (0, span.source.display_name, span.line, span.start)


def _parse_define(text: str) -> tuple[str, int]:
    name, _, value = text.partition("=")
    if not name or not (name[0].isalpha() or name[0] in "_.%") or not all(c.isalnum() or c in "_.%" for c in name):
        raise click.BadParameter(f"'{name}' is not a symbol name", param_hint="'-D'")
    if name.upper() in isa.RESERVED_WORDS:
        raise click.BadParameter(f"'{name}' is a reserved word", param_hint="'-D'")
    if not value:
        return name, 1
    try:
        n = int(value, 0) if not value.startswith("&") else int(value[1:], 16)
    except ValueError:
        try:
            n = parse_address(value)
        except ValueError:
            raise click.BadParameter(f"'{value}' is not a number", param_hint="'-D'") from None
    if not MIN_NUMBER <= n <= MAX_NUMBER:
        raise click.BadParameter(f"'{value}' does not fit in 32 bits", param_hint="'-D'")
    return name, n


@click.group(context_settings={"help_option_names": ["-h", "--help"]})
@click.version_option(__version__, prog_name="panasm")
def main():
    """A modern assembler for the NS32000 family, in National Semiconductor's syntax.

    It produces flat binaries, with INF files carrying their load and execution addresses,
    and DFS and ADFS disc images that run them under Pandora on the Acorn 32016 second processor.
    It also produces object modules for Panos's linker.
    """


@main.command("asm")
@click.argument("source_filepath", metavar="SOURCE", type=click.Path(exists=True, dir_okay=False, path_type=Path))
@click.option("-o", "--output", "output_filepath", type=click.Path(dir_okay=False, path_type=Path),
              help="File to write. Default: SOURCE without its extension, or with .aof for an object module.")
@click.option("--format", "output_format", type=click.Choice(OUTPUT_FORMATS), default="binary", show_default=True,
              help="A flat binary, or a module in Acorn Object Format for Panos's link command.")
@click.option("--timestamp", metavar="TIME", callback=_parse_timestamp,
              help="With --format aof: record a time, 'now' or as 2026-12-31 23:59:59. Default: none, "
                   "so that the same source always gives the same object.")
@click.option("--load", "load_address", type=ADDRESS,
              help="Load address (0x1000, &1000 or H'1000). Default: the source's first .org.")
@click.option("--exec", "exec_spec", metavar="ADDRESS|SYMBOL",
              help="Execution address, or a label. Default: the source's .entry, else the load address.")
@click.option("--cpu", type=click.Choice(sorted(isa.PROCESSOR_SETS)), default=isa.DEFAULT_PROCESSOR_SET,
              show_default=True, help="Processor set: which instructions and registers exist.")
@click.option("--name", "acorn_name", help="Acorn file name in the INF file and on disc. Default: from the output.")
@click.option("--inf/--no-inf", default=None, help="Write an INF file beside the binary. Default: yes.")
@click.option("-l", "--listing", "listing_filepath", type=click.Path(dir_okay=False, path_type=Path),
              help="Write a listing of addresses, bytes and source, with the symbol table.")
@click.option("-I", "--include-dir", "include_dirpaths", multiple=True,
              type=click.Path(file_okay=False, path_type=Path), help="Directory to search for .include files.")
@click.option("-D", "--define", "define_texts", multiple=True, metavar="NAME[=VALUE]",
              help="Define a numeric symbol (default value 1).")
@click.option("--errata/--no-errata", default=True, show_default=True,
              help="Warn about code that triggers known NS32016 Rev. N, NS32081 and NS32082 bugs.")
@click.option("--warnings-as-errors", is_flag=True, help="Treat warnings as errors.")
@click.option("--max-errors", default=50, show_default=True, help="Stop after this many errors.")
@click.option("--disc", "disc_filepath", type=click.Path(dir_okay=False, path_type=Path),
              help="Also put the program on this DFS (.ssd) or ADFS (.ads, .adm or .adl) image, creating it if needed.")
@click.option("--boot", is_flag=True, help="With --disc: make the disc run the program on SHIFT-BREAK.")
@click.option("--zip", "zip_filepath", type=click.Path(dir_okay=False, path_type=Path),
              help="Also put the program in this ZIP archive, with its load and execution addresses "
                   "kept for RISC OS archivers: for copying to an Econet file server.")
@click.option("--color/--no-color", default=None, help="Colour diagnostics. Default: when writing to a terminal.")
def asm_command(source_filepath, output_filepath, output_format, timestamp, load_address, exec_spec, cpu, acorn_name,
                inf, listing_filepath,
                include_dirpaths, define_texts, errata, warnings_as_errors, max_errors, disc_filepath, boot, zip_filepath, color):
    """Assemble SOURCE into a flat binary or an object module."""
    color = sys.stderr.isatty() if color is None else color
    defines = dict(_parse_define(t) for t in define_texts)
    if boot and not disc_filepath:
        raise click.UsageError("--boot needs --disc")
    object_format = output_format == "aof"
    if object_format:
        for option, value in (("--load", load_address), ("--exec", exec_spec), ("--name", acorn_name), ("--inf", inf),
                              ("--disc", disc_filepath), ("--zip", zip_filepath)):
            if value is not None and value is not False:
                raise click.UsageError(f"{option} cannot be used with --format aof: an object module is not a "
                                       "program until Panos's link command has made it one")
        inf = False
    elif timestamp:
        raise click.UsageError("--timestamp needs --format aof")
    inf = inf is not False
    if output_filepath is None and object_format:
        output_filepath = source_filepath.with_suffix(".aof")
        if output_filepath == source_filepath:
            raise click.UsageError(f"the output would replace {source_filepath}. Use -o.")
    elif output_filepath is None:
        output_filepath = source_filepath.with_suffix("")
        if output_filepath == source_filepath:
            output_filepath = source_filepath.with_name(source_filepath.name + ".bin")
    acorn_name = acorn_name or output_filepath.stem.upper()
    if inf or disc_filepath or zip_filepath:
        problem = acorn_name_problem(acorn_name, dfs=disc_filepath is not None and is_dfs_image(disc_filepath))
        if problem:
            raise click.UsageError(f"'{acorn_name}' cannot be an Acorn file name: {problem}. Use --name.")

    sink = DiagnosticSink(max_errors=max_errors, warnings_as_errors=warnings_as_errors)
    assembler = Assembler(cpu, load_address=load_address, include_dirpaths=list(include_dirpaths),
                          defines=defines, errata=errata, sink=sink, output_format=output_format,
                          timestamp=timestamp)
    assembly = assembler.assemble_file(source_filepath)

    def flush():
        for diagnostic in sorted(sink.diagnostics, key=_position):
            click.echo(render(diagnostic, color) + "\n", err=True)
        summary = render_summary(sink, color)
        if summary:
            click.echo(summary, err=True)

    if assembly is None:
        flush()
        sys.exit(1)
    if assembly.module is not None:
        flush()
        write_binary(assembly, output_filepath)
        written = [output_filepath]
        if listing_filepath:
            write_listing(assembly, listing_filepath)
            written.append(listing_filepath)
        sizes = ", ".join(f"{a.length} bytes in {a.key}" for a in assembly.module.areas.values() if a.length)
        click.echo(f"{source_filepath}: module {assembly.module.name}, {sizes or 'empty'}; "
                   f"wrote {', '.join(str(p) for p in written)}", err=True)
        return
    if not assembly.origin_given:
        sink.error("no load address", None,
                   help="start the source with .org H'1000 (for example), or pass --load 0x1000")
        flush()
        sys.exit(1)

    exec_address = assembly.entry if assembly.entry is not None else assembly.origin
    if exec_spec:
        try:
            exec_address = parse_address(exec_spec)
        except ValueError:
            sym = assembly.symbols.get(exec_spec)
            if sym is None or sym.value.kind not in (K.ADDRESS, K.NUMBER):
                sink.error(f"--exec {exec_spec}: not an address or a label of the program")
                flush()
                sys.exit(1)
            exec_address = sym.value.num
    if not assembly.origin <= exec_address < max(assembly.end, assembly.origin + 1):
        sink.warning(f"the execution address H'{exec_address:X} is outside the program "
                     f"(H'{assembly.origin:X} to H'{assembly.end:X})")
        if warnings_as_errors:
            flush()
            sys.exit(1)
    flush()
    programs = [(acorn_name, assembly.image, assembly.origin, exec_address)]
    if disc_filepath:
        try:
            check_disc(disc_filepath, programs)         # before writing anything
        except ValueError as exc:
            raise click.ClickException(str(exc)) from None

    write_binary(assembly, output_filepath)
    written = [output_filepath]
    if inf:
        written.append(write_inf(output_filepath, acorn_name, assembly.origin, exec_address, len(assembly.image)))
    if listing_filepath:
        write_listing(assembly, listing_filepath)
        written.append(listing_filepath)
    if disc_filepath:
        try:
            write_disc(disc_filepath, programs, boot=acorn_name if boot else None)
        except (ValueError, OSError) as exc:
            raise click.ClickException(str(exc)) from None
        written.append(disc_filepath)
    if zip_filepath:
        try:
            write_zip(zip_filepath, programs)
        except (ValueError, OSError) as exc:
            raise click.ClickException(str(exc)) from None
        written.append(zip_filepath)
    click.echo(f"{source_filepath}: {len(assembly.image)} bytes at H'{assembly.origin:X}, "
               f"exec H'{exec_address:X}; wrote {', '.join(str(p) for p in written)}", err=True)


@main.command("disc")
@click.argument("image_filepath", metavar="IMAGE", type=click.Path(dir_okay=False, path_type=Path))
@click.argument("program_filepaths", metavar="PROGRAM...", nargs=-1, required=True,
                type=click.Path(exists=True, dir_okay=False, path_type=Path))
@click.option("--boot", "boot_name", metavar="NAME", help="Write a !BOOT that runs NAME on SHIFT-BREAK.")
@click.option("--title", help="Disc title.")
@click.option("--new", is_flag=True, help="Start a new image (and archive), replacing any existing one.")
@click.option("--zip", "zip_filepath", type=click.Path(dir_okay=False, path_type=Path),
              help="Also put the programs, but not !BOOT, in this ZIP archive.")
def disc_command(image_filepath, program_filepaths, boot_name, title, new, zip_filepath):
    """Put PROGRAMs, with their INF files, on a DFS (.ssd) or ADFS (.ads, .adm or .adl) floppy IMAGE.

    An existing image (or archive) is updated: programs of the same name are replaced.
    """
    try:
        programs = [read_program(p) for p in program_filepaths]
        names = {p[0].upper() for p in programs}
        if boot_name and boot_name.upper() not in names:
            raise click.UsageError(f"--boot {boot_name}: no program of that name is being written")
        write_disc(image_filepath, programs, boot=boot_name, title=title, new=new)
        if zip_filepath:
            write_zip(zip_filepath, programs, new=new)
    except (ValueError, OSError) as exc:
        raise click.ClickException(str(exc)) from None
    for name, data, load, exec_address in programs:
        click.echo(f"{image_filepath}: {name}, {len(data)} bytes, load H'{load:X}, exec H'{exec_address:X}",
                   err=True)
    if zip_filepath:
        click.echo(f"{zip_filepath}: {', '.join(p[0] for p in programs)}", err=True)


@main.command("cpus")
def cpus_command():
    """List the processor sets."""
    for name, pset in isa.PROCESSOR_SETS.items():
        click.echo(f"{name:12} {pset.description}")

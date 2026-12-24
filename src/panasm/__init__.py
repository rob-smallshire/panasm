"""panasm: a modern assembler for the National Semiconductor NS32000 family."""

__version__ = "0.2.0"


def main() -> None:
    from panasm.cli import main as cli_main

    cli_main()

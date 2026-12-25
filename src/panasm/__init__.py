"""panasm: a modern assembler for the National Semiconductor NS32000 family."""

__version__ = "0.3.1"


def main() -> None:
    from panasm.cli import main as cli_main

    cli_main()

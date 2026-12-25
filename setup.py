"""The extension module: the C core, with its binding to Python. Everything else is in pyproject.toml."""
import sysconfig
from pathlib import Path

from setuptools import Extension, setup

PROGRAM_FILENAMES = {"paio.c", "pamain.c"}  # the standalone program's own
# One wheel serves Python 3.12 and every later version, except the free-threaded builds, which have no stable ABI.
stable_abi = not sysconfig.get_config_var("Py_GIL_DISABLED")

core_filepaths = [p.as_posix() for p in sorted(Path("core").glob("*.c")) if p.name not in PROGRAM_FILENAMES]
setup(
    ext_modules=[Extension(
        "panasm._core",
        sources=["src/panasm/_core.c", *core_filepaths],
        depends=[p.as_posix() for p in sorted(Path("core").glob("*.h"))],
        include_dirs=["core"],
        define_macros=[("Py_LIMITED_API", "0x030C0000")] if stable_abi else [],
        py_limited_api=stable_abi,
    )],
    options={"bdist_wheel": {"py_limited_api": "cp312"}} if stable_abi else {},
)

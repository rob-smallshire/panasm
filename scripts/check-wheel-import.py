"""Fail unless panasm is imported from an installed wheel, so that tests can't pass against the source."""
import sys
from pathlib import Path

import panasm

where = Path(panasm.__file__).resolve()
if "site-packages" not in where.parts:
    sys.exit(f"panasm was imported from the source tree, not a wheel: {where}")
print(f"panasm was imported from the wheel: {where}")

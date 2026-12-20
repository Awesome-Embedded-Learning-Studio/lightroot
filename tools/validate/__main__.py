"""Run from a checkout with `python3 tools/validate` without installing the package."""

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent / "src"))

from lightroot_validate.cli import main  # noqa: E402

raise SystemExit(main())

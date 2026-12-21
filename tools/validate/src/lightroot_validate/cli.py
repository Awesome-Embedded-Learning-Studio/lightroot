"""Command-line interface for the independent LightRoot TOML checker."""

from __future__ import annotations

import argparse
import sys
from dataclasses import replace
from pathlib import Path

from .validator import Validator


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        prog="lightroot-validate",
        description="Check LightRoot TOML without downloading sources or running build steps.",
        epilog=(
            "Recipes are always checked. File arguments are relative to the current directory. "
            "Example: python3 tools/validate --strict-order config/cinux/x86_64.toml"
        ),
    )
    parser.add_argument(
        "paths",
        type=Path,
        nargs="*",
        help="files or directories (default: config packages toolchains)",
    )
    parser.add_argument(
        "--root",
        type=Path,
        default=Path.cwd(),
        help="working directory used by lightroot for relative inputs (default: cwd)",
    )
    parser.add_argument(
        "--strict-order", action="store_true", help="treat build-order suggestions as errors"
    )
    parser.add_argument(
        "--check-files",
        action="store_true",
        help="check local sources, layers, configs, patches, scripts and base/verify archives",
    )
    args = parser.parse_args(argv)
    root: Path = args.root
    if not root.is_dir():
        parser.error(f"invalid --root: {root}")
    trees = [root / name for name in ("config", "packages", "toolchains")]
    paths: list[Path] = args.paths or [tree for tree in trees if tree.is_dir()]
    inputs: set[Path] = set()
    try:
        for path in paths:
            if path.is_dir() and path.samefile(root) and all(tree.is_dir() for tree in trees):
                # A checkout also contains unrelated TOML, e.g. this tool's pyproject.toml.
                for tree in trees:
                    inputs.update(tree.rglob("*.toml"))
            elif path.is_dir():
                inputs.update(path.rglob("*.toml"))
            else:
                inputs.add(path)
    except OSError as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    if not inputs:
        print("error: no LightRoot TOML files found", file=sys.stderr)
        return 1
    validator = Validator(root, check_files=args.check_files)
    issues = validator.check(sorted(inputs))
    errors = 0
    for issue in issues:
        if args.strict_order and issue.warning:
            issue = replace(issue, warning=False)
        print(issue, file=sys.stderr)
        if not issue.warning:
            errors += 1
    warnings = len(issues) - errors
    print(f"Checked {len(validator.documents)} TOML files: {errors} errors, {warnings} warnings")
    return int(errors > 0)

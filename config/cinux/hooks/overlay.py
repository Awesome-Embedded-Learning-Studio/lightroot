#!/usr/bin/env python3
"""Generate the x86-64 development layer using a trusted CinuxOS checkout."""

import argparse
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import tempfile


def input_directory(name):
    path = Path(os.environ.get(name, ""))
    if not path.is_absolute() or not path.is_dir():
        raise ValueError(f"{name} must name an existing absolute directory")
    return path.resolve(strict=True)


def check_staging(staging):
    # The generator preserves these links, then writes through the copied tree.
    # Directory aliases and links to bin/ping are unsafe: it replaces bin/ping
    # with an absolute guest symlink before finishing the overlay.
    for link in staging.rglob("*"):
        if not link.is_symlink():
            continue
        # Check each hop before following the chain. A path that leaves staging
        # and re-enters it by name would resolve differently after copying.
        target = link.parent
        for part in link.readlink().parts:
            target = target.parent if part == ".." else target / part
            if not target.is_relative_to(staging):
                raise ValueError(f"unsafe staging link: {link}")
        if target == staging / "bin/ping" or not link.is_file():
            raise ValueError(f"unsafe staging link: {link}")


def generate(output):
    if os.environ.get("LIGHTROOT_ARCH") != "x86_64":
        raise ValueError("LIGHTROOT_ARCH must be x86_64")
    if platform.system() != "Linux" or platform.machine() != "x86_64":
        raise ValueError("the Cinux development overlay requires an x86-64 Linux host")
    source = input_directory("CINUX_SOURCE")
    build = input_directory("CINUX_BUILD")
    work = Path.cwd()
    if work.is_relative_to(source) or work.is_relative_to(build):
        raise ValueError("the private work directory must be outside the Cinux inputs")
    if not output.is_absolute() or output.parent != work or os.path.lexists(output):
        raise ValueError(f"expected a new overlay directory directly under {work}")

    generator = source / "user/rootfs/buildroot/prepare.py"
    staging = build / "toolchain-staging"
    desk = build / "glibc/vesper-desk"
    if not generator.is_file():
        raise ValueError(f"missing Cinux overlay generator: {generator}")
    if staging.is_symlink() or not staging.is_dir() or not desk.is_file():
        raise ValueError(f"expected toolchain-staging and glibc/vesper-desk in {build}")

    # prepare.py clears buildroot/overlay. Give it a disposable build directory
    # with independent copies of both prerequisites, never the original build.
    with tempfile.TemporaryDirectory(dir=work) as scratch:
        private = Path(scratch)
        shutil.copytree(staging, private / "toolchain-staging", symlinks=True)
        check_staging(private / "toolchain-staging")
        (private / "glibc").mkdir()
        shutil.copy2(desk, private / "glibc/vesper-desk")
        subprocess.run(
            [sys.executable, "-IB", generator, "--overlay-only", "--arch", "x86_64",
             "--build-dir", private], cwd=private, check=True,
            env={"HOME": scratch, "TMPDIR": scratch, "LC_ALL": "C", "PATH": os.environ["PATH"]},
        )
        overlay = private / "buildroot/overlay"
        if not overlay.is_dir() or overlay.resolve(strict=True) != overlay:
            raise ValueError("Cinux generator did not produce a private overlay directory")
        overlay.rename(output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    try:
        generate(args.output)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.error(str(error))

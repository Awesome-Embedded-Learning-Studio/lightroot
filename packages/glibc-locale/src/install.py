"""Build C.UTF-8 with the ARM SDK's glibc and locale definitions."""

import subprocess
import sys
from pathlib import Path


sysroot, destdir = map(Path, sys.argv[1:])
i18n = sysroot / "usr/share/i18n"
localedef = sysroot / "usr/bin/localedef"

# Fail before localedef can fall back to the build system's locale data.
for source in (localedef, i18n / "locales/C", i18n / "charmaps/UTF-8.gz"):
    if not source.is_file():
        sys.exit(f"Missing ARM SDK locale input: {source}")

output = destdir / "usr/lib/locale/C.utf8"
output.parent.mkdir(parents=True, exist_ok=True)
subprocess.run(
    [
        "qemu-arm-static", "-L", sysroot, "-E", f"I18NPATH={i18n}",
        localedef, "--no-archive", "-i", "C", "-f", "UTF-8", output,
    ],
    check=True,
)

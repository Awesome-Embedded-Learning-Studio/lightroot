"""Cross-build the Qt demos with a relocated, trusted LightRoot SDK on Linux."""

from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

BUTTON = Path(__file__).resolve().parents[2] / "packages/qt-button/src"
EXAMPLES = {"button_click": "qt/button_click", "light-meter": "light-meter", "level-tool": "level-tool"}


def sandbox() -> list[str]:
    # No host HOME, /opt, original build tree, or network. Keep CMake's own
    # modules in /usr/share/cmake but hide installed development packages.
    args = ["bwrap", "--unshare-all", "--die-with-parent", "--new-session",
            "--ro-bind", "/usr", "/usr", "--ro-bind", "/etc", "/etc",
            "--dev", "/dev", "--proc", "/proc", "--tmpfs", "/tmp", "--dir", "/tmp/home",
            "--clearenv", "--setenv", "HOME", "/tmp/home", "--setenv", "LC_ALL", "C.UTF-8",
            "--setenv", "PATH", "/usr/bin:/bin:/usr/sbin:/sbin"]
    for path in map(Path, ("/bin", "/sbin", "/lib", "/lib64")):
        if path.is_symlink():
            args += ["--symlink", str(path.readlink()), str(path)]
        elif path.is_dir():
            args += ["--ro-bind", str(path), str(path)]
    # Also mask real Qt shared objects so SDK tools cannot silently load a
    # desktop libQt6Core through the system dynamic loader's cache.
    prefixes = {Path("/usr"), Path("/usr/share"), Path("/usr/lib"), Path("/usr/lib64").resolve(),
                *Path("/usr/lib").glob("*-linux-gnu")}
    for prefix in sorted(prefixes):
        for name in ("qt5", "qt6", "pkgconfig", "cmake", "include", "local"):
            path = prefix / name
            if path.is_dir() and path != Path("/usr/share/cmake"):
                args += ["--tmpfs", str(path)]
        for lib in prefix.glob("libQt*.so*"):
            if lib.is_file() and not lib.is_symlink():
                args += ["--ro-bind", "/dev/null", str(lib)]
    return args


def run(args: list[str], *, capture: bool = False) -> str:
    result = subprocess.run(args, check=True, text=True, stdout=subprocess.PIPE if capture else None)
    return result.stdout or ""


def check_elf(command: list[str], path: str) -> None:
    elf = run(command + ["readelf", "-h", "-d", path], capture=True)
    if not (re.search(r"Class:\s+ELF32\b", elf) and re.search(r"Machine:\s+ARM\b", elf)
            and "hard-float ABI" in elf and "[libQt6Widgets.so.6]" in elf):
        raise RuntimeError(f"{path}: expected an ARM hard-float ELF linked with Qt 6 Widgets")
    for search in re.findall(r"\((?:RPATH|RUNPATH)\).*?\[(.*?)\]", elf):
        for item in search.split(":"):
            if item and item not in ("/lib", "/usr/lib") and not item.startswith(("$ORIGIN", "${ORIGIN}")):
                raise RuntimeError(f"{path}: unexpected runtime library path {item!r}")
    print(f"ELF OK: {path} (ARM32 hard-float, Qt6Widgets)", flush=True)


def check_incremental(command: list[str], work: Path, style: Path) -> None:
    # The Ninja log records actual commands even if they reproduce identical
    # object bytes. An RCC output can occur twice, as absolute and relative paths.
    build = work / "qt-button"
    log = build / ".ninja_log"
    before = log.read_bytes()
    binary = (build / "qt-button").read_bytes()
    rebuild = command + ["cmake", "--build", "/work/qt-button", "--parallel", "4"]
    run(rebuild)
    if log.read_bytes() != before:
        raise RuntimeError("qt-button: Ninja executed build steps with unchanged sources")
    print("Incremental OK: no work on unchanged sources", flush=True)

    original = style.read_text()
    if original.count("color: #173b7d") != 1:
        raise RuntimeError("qt-button: expected one blue button text rule in style.qss")
    style.write_text(original.replace("color: #173b7d", "color: #702080"))
    run(rebuild)
    after = log.read_bytes()
    if not after.startswith(before):
        raise RuntimeError("qt-button: Ninja log was replaced during incremental build")
    changed = {Path(line.split("\t")[3]).name for line in after[len(before):].decode().splitlines()}
    if changed != {"qrc_resources.cpp", "qrc_resources.cpp.o", "qt-button"}:
        raise RuntimeError(f"qt-button: expected only RCC, resource compilation and relink, got {sorted(changed)}")
    if binary == (build / "qt-button").read_bytes():
        raise RuntimeError("qt-button: modified QSS did not change the executable")
    print("Incremental OK: QSS changed only RCC output, the resource object and qt-button", flush=True)


def verify(args: argparse.Namespace, tmp: Path) -> None:
    unpack, work = tmp / "unpack", tmp / "work"
    unpack.mkdir()
    work.mkdir()
    base = sandbox()
    # Unpack in a separate namespace. During compilation even the extracted
    # SDK is read-only and the archive is no longer mounted.
    run(base + ["--ro-bind", str(args.archive.resolve()), "/sdk.tar.gz", "--bind", str(unpack), "/unpack",
                "--chdir", "/unpack", "tar", "-xzf", "/sdk.tar.gz", "--no-same-owner", "--no-same-permissions"])
    sdk = f"/tmp/{tmp.name}/sdk"
    for filename in ("environment-setup", "cmake/lightroot-toolchain.cmake"):
        if not (unpack / "sdk" / filename).is_file():
            raise RuntimeError(f"missing sdk/{filename} in {args.archive}")
    print(f"Testing relocated SDK at {sdk}", flush=True)
    button = shutil.copytree(BUTTON, tmp / "button-src")
    command = base + ["--ro-bind", str(unpack), str(Path(sdk).parent), "--bind", str(work), "/work",
                      "--ro-bind", str(button), "/button-src", "--chdir", "/work"]
    sources = {"qt-button": "/button-src"}
    if args.examples:
        for path in ["common", *EXAMPLES.values()]:
            command += ["--ro-bind", str((args.examples / path).resolve()), "/examples/" + path]
        sources.update({name: "/examples/" + folder for name, folder in EXAMPLES.items()})
    command += ["bash", "--noprofile", "--norc", "-ec", 'source "$1/environment-setup"; shift; exec "$@"',
                "sdk-test", sdk]
    env = dict(entry.split("=", 1) for entry in run(command + ["env", "-0"], capture=True).split("\0") if "=" in entry)
    for key in ("CC", "CXX", "PKG_CONFIG_SYSROOT_DIR", "PKG_CONFIG_LIBDIR"):
        if not all(value.startswith(sdk + "/") for value in env.get(key, "").split(":")):
            raise RuntimeError(f"{key} does not point into the relocated SDK: {env.get(key)!r}")
    pc = run(command + ["pkg-config", "--variable=pcfiledir", "Qt6Widgets"], capture=True).strip()
    if not pc.startswith(env["PKG_CONFIG_SYSROOT_DIR"] + "/"):
        raise RuntimeError(f"pkg-config selected Qt6Widgets outside the target sysroot: {pc}")
    print(f"pkg-config OK: {pc}", flush=True)
    for name, src in sources.items():
        build = f"/work/{name}"
        run(command + ["cmake", "-S", src, "-B", build, "-G", "Ninja",
                       f"-DCMAKE_TOOLCHAIN_FILE={sdk}/cmake/lightroot-toolchain.cmake",
                       "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_INSTALL_PREFIX=/usr"])
        cache = (work / name / "CMakeCache.txt").read_text()
        qt = re.findall(r"^Qt6\w*_DIR:[^=]+=(/.+)$", cache, re.MULTILINE)
        if not qt or any(not path.startswith(sdk + "/") for path in qt):
            raise RuntimeError(f"{name}: CMake Qt paths do not belong to this SDK: {qt}")
        run(command + ["cmake", "--build", build, "--parallel", "4"])
        if name == "qt-button":
            check_incremental(command, work, button / "style.qss")
        check_elf(command, f"{build}/{name}")
        run(command + ["env", "DESTDIR=/work/install", "cmake", "--install", build])
        check_elf(command, "/work/install/usr/bin/" + name)

    if args.install_dir:
        # Publish only the checked executables, never a deployment script's
        # incidental libraries, and never follow links out of the temporary tree.
        binaries = [work / "install/usr/bin" / name for name in sources]
        for binary in binaries:
            if not binary.is_file() or binary.resolve() != binary or not os.access(binary, os.X_OK):
                raise RuntimeError(f"invalid installed executable: {binary}")
        args.install_dir.mkdir(parents=True, exist_ok=False)
        destination = args.install_dir / "usr/bin"
        destination.mkdir(parents=True)
        for binary in binaries:
            with (destination / binary.name).open("xb") as output:
                output.write(binary.read_bytes())
                os.fchmod(output.fileno(), 0o755)
        print(f"Installed {', '.join(sources)} in {destination}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, help="trusted sdk.tar.gz containing sdk/")
    parser.add_argument("--examples", type=Path, help="also cross-build the three Qt apps in imx-forge/examples")
    parser.add_argument("--install-dir", type=Path, help="new DESTDIR for the demos, including the restyled qt-button")
    args = parser.parse_args()
    if not args.archive.is_file():
        parser.error(f"missing SDK archive: {args.archive}")
    if args.install_dir and os.path.lexists(args.install_dir):
        parser.error(f"refusing to overwrite existing installation layer: {args.install_dir}")
    if args.examples:
        for path in ["common", *EXAMPLES.values()]:
            if not (args.examples / path / "CMakeLists.txt").is_file():
                parser.error(f"missing example project: {args.examples / path}")
    try:
        with tempfile.TemporaryDirectory(prefix="lightroot-sdk-") as tmp:
            verify(args, Path(tmp).resolve())
    except subprocess.CalledProcessError as error:
        print(f"SDK test failed (exit {error.returncode}): {' '.join(error.cmd[-6:])}", file=sys.stderr)
        return 1
    except (OSError, RuntimeError) as error:
        print(f"SDK test failed: {error}", file=sys.stderr)
        return 1
    print("PASS: relocated SDK and Qt examples")
    return 0


if __name__ == "__main__":
    sys.exit(main())

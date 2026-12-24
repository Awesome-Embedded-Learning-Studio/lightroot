"""Boot a LightRoot i.MX6ULL rootfs.tar on QEMU's i.MX6UL EVK and probe the guest."""

from __future__ import annotations

import argparse
import json
import os
import re
import select
import socket
import struct
import subprocess
import sys
import tempfile
import time
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BOOT = ROOT.parent / "imx-forge/out/linux/arch/arm/boot"
QT_EXIT = rb"(?m)^LR_QT_EXIT=(\d+)\r?\n"

# Each command runs in the shell reached via getty, not in a replacement init.
# The null PCM exercises libasound and its configuration without a physical codec.
CHECKS = [
    ("login", 'id && test "$(id -u)" = 0 && test "$(tty)" = /dev/ttymxc0'),
    ("ownership", 'test "$(stat -c %u:%g:%a /etc/shadow)" = 0:0:600 && test "$(stat -c %u:%g:%a /bin/busybox)" = 0:0:755'),
    ("init", 'cat /proc/1/comm && test "$(readlink /proc/1/exe)" = /bin/busybox'),
    ("shell", '/bin/sh -c "uname -a && ls -1 /"'),
    ("mounts", "mountpoint -q /proc && mountpoint -q /sys && mountpoint -q /dev/pts && mountpoint -q /run"),
    ("loopback", "ip addr show dev lo | grep '127.0.0.1/'"),
    ("services", "pidof crond && pidof syslogd && pidof klogd && ! pidof telnetd"),
    ("firmware", "test -s /lib/firmware/imx/sdma/sdma-imx6q.bin"),
    ("runtime", "test ! -e /usr/include && test ! -e /usr/lib/pkgconfig && test ! -e /usr/bin/gperf"),
    ("udevd", "udevadm control --timeout=30 --reload && udevadm settle --timeout=30"),
    ("uart", "udevadm info --query=path --name=/dev/ttymxc0"),
    ("hwdb", "udevadm hwdb --test=usb:v1D6Bp0002 | grep 'ID_VENDOR_FROM_DATABASE=Linux Foundation'"),
    ("alsa", "aplay --version && arecord --version && aplay -L | grep '^null$'"),
    ("record", "arecord -q -D null -t raw -f S16_LE -c 1 -r 8000 -d 1 /tmp/probe.raw"),
    ("size", 'test "$(wc -c </tmp/probe.raw)" = 16000'),
    ("play", "aplay -q -D null -t raw -f S16_LE -c 1 -r 8000 /tmp/probe.raw"),
]
for tool in ("amixer", "alsamixer", "alsactl", "alsaucm", "speaker-test"):
    CHECKS.append((tool, f"{tool} --help >/dev/null"))


def png(pixels: bytes) -> bytes:
    """Encode a 480x272 RGB frame without an image-library dependency."""
    def chunk(tag: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))

    header = struct.pack(">IIBBBBB", 480, 272, 8, 2, 0, 0, 0)
    stride = 480 * 3
    rows = b"".join(b"\0" + pixels[i:i + stride] for i in range(0, len(pixels), stride))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header)
            + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def screenshot(work: Path, stage: str, color: str, output: Path | None, deadline: float) -> bytes:
    """Ask QEMU for the actual LCD output, independent of the guest's status messages."""
    ppm = work / f"{stage}.ppm"
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as sock:
        sock.settimeout(max(0.1, min(10, deadline - time.monotonic())))
        sock.connect(str(work / "qmp.sock"))
        with sock.makefile("rb") as stream:
            if "QMP" not in json.loads(stream.readline()):
                raise RuntimeError("invalid QMP greeting")
            for command in ({"execute": "qmp_capabilities"},
                            {"execute": "screendump", "arguments": {"filename": ppm.name}}):
                sock.sendall(json.dumps(command).encode() + b"\n")
                response = json.loads(stream.readline())
                while "event" in response:
                    response = json.loads(stream.readline())
                if "return" not in response:
                    raise RuntimeError(f"QMP {command['execute']} failed: {response}")

    header, _, pixels = ppm.read_bytes().partition(b"\n255\n")
    if header.split() != [b"P6", b"480", b"272"] or len(pixels) != 480 * 272 * 3:
        raise RuntimeError(f"expected 480x272 RGB screenshot, got {header[:60]!r}")
    if output is not None:
        output.mkdir(parents=True, exist_ok=True)
        with (output / f"qt-{stage}.png").open("xb") as file:
            file.write(png(pixels))
    rgb = bytes.fromhex(color)
    count = sum(pixels[i:i + 3] == rgb for i in range(0, len(pixels), 3))
    print(f"QMP {stage}: #{color} covers {count / (480 * 272):.2%} of 480x272", flush=True)
    if count * 100 < 15 * 480 * 272:
        raise RuntimeError(f"{stage} screen has less than 15% #{color}")
    return pixels


def probe(vm: subprocess.Popen, args: argparse.Namespace, work: Path) -> None:
    deadline = time.monotonic() + args.timeout
    pending = b""

    def expect(stage: str, pattern: bytes) -> re.Match[bytes]:
        nonlocal pending
        while True:
            errors = (b"Kernel panic", b"Login incorrect", b"Password:", b"Failed to start /etc/init.d/")
            if any(error in pending for error in errors):
                raise RuntimeError(f"guest failed during {stage}")
            if match := re.search(pattern, pending):
                pending = pending[match.end():]
                return match
            if exited := re.search(QT_EXIT, pending):
                raise RuntimeError(f"qt-button exited before {stage} (status {int(exited[1])})")
            remaining = deadline - time.monotonic()
            if remaining <= 0 or not select.select([vm.stdout], [], [], remaining)[0]:
                raise RuntimeError(f"timeout waiting for {stage}")
            chunk = os.read(vm.stdout.fileno(), 4096)
            if not chunk:
                raise RuntimeError(f"QEMU exited before {stage}")
            sys.stdout.buffer.write(chunk)
            sys.stdout.buffer.flush()
            pending = (pending + chunk)[-8192:]

    def send(command: str) -> None:
        vm.stdin.write(command.encode("ascii") + b"\r")
        vm.stdin.flush()

    expect("login prompt", rb"login: ")
    send("root")
    expect("root shell", rb"# ")
    send("stty -echo && PS1='' && echo LR_''READY")
    expect("serial setup", rb"LR_READY\r?\n")
    for name, command in CHECKS:
        # Formatting the result in the guest prevents a terminal echo matching it.
        send(command + f"; printf '\\nLR_{name}=%s\\n' \"$?\"")
        result = expect(name, rb"LR_" + name.encode() + rb"=(\d+)\r?\n")
        if result[1] != b"0":
            raise RuntimeError(f"{name} failed: {command}")

    if args.qt:
        send("export LC_ALL=C.UTF-8 QT_QPA_PLATFORM=linuxfb QT_QPA_FB_DISABLE_INPUT=1")
        send("/usr/bin/qt-button --probe; printf '\\nLR_QT_%s=%s\\n' EXIT \"$?\"")
        expect("Qt ready", rb"(?m)^LR_QT_READY\r?\n")
        before = screenshot(work, "ready", "173b7d", args.screenshots, deadline)
        send("click")
        expect("Qt click", rb"(?m)^LR_QT_CLICKED\r?\n")
        after = screenshot(work, "clicked", "e64419", args.screenshots, deadline)
        if before == after:
            raise RuntimeError("Qt click did not change the screen")
        send("quit")
        result = expect("Qt exit", QT_EXIT)
        if result[1] != b"0":
            raise RuntimeError(f"qt-button exited with status {int(result[1])}")


def boot(args: argparse.Namespace) -> None:
    work = ROOT / "out/boot"
    work.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=work) as tmp:
        # libarchive-enabled mke2fs retains the archive's numeric IDs and modes.
        # The source tree is never extracted or modified on the host.
        subprocess.run(
            ["mke2fs", "-q", "-t", "ext4", "-F", "-d", args.archive.resolve(), "sd.img", "256M"],
            cwd=tmp, check=True,
        )
        command = [
            args.qemu, "-machine", "mcimx6ul-evk", "-m", "512M",
            "-kernel", args.kernel.resolve(), "-dtb", args.dtb.resolve(),
            "-append", "console=ttymxc0,115200 root=/dev/mmcblk1 rootwait rw loglevel=3",
            "-drive", "file=sd.img,if=sd,index=1,format=raw",
            "-nic", "none", "-display", "none", "-monitor", "none", "-serial", "stdio", "-no-reboot",
        ]
        if args.qt:
            command.extend(["-qmp", "unix:qmp.sock,server=on,wait=off"])
        with subprocess.Popen(
            command, cwd=tmp, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT
        ) as vm:
            try:
                probe(vm, args, Path(tmp))
            finally:
                vm.terminate()
                try:
                    vm.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    vm.kill()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, help="LightRoot rootfs.tar")
    parser.add_argument("--kernel", type=Path, default=BOOT / "zImage")
    parser.add_argument("--dtb", type=Path, default=BOOT / "dts/nxp/imx/imx6ul-14x14-evk.dtb")
    parser.add_argument("--qemu", default="qemu-system-arm", help="executable name or absolute path")
    parser.add_argument("--timeout", type=int, default=300, help="total guest time limit in seconds")
    parser.add_argument("--qt", action="store_true", help="probe the Qt button on the emulated LCD")
    parser.add_argument("--screenshots", type=Path, metavar="DIR", help="save both --qt frames as PNG")
    args = parser.parse_args()
    if args.screenshots is not None and not args.qt:
        parser.error("--screenshots requires --qt")
    for path in (args.archive, args.kernel, args.dtb):
        if not path.is_file():
            parser.error(f"not a file: {path}")
    if args.timeout < 1:
        parser.error("--timeout must be positive")
    try:
        boot(args)
    except (OSError, RuntimeError, json.JSONDecodeError, subprocess.CalledProcessError) as exc:
        print(f"\nFAIL: {exc}", file=sys.stderr)
        return 1
    print(f"PASS: {len(CHECKS)} guest checks (ttymxc0, BusyBox, services, eudev, ALSA null PCM)")
    if args.qt:
        print("PASS: Qt linuxfb displayed both button states and exited normally")
    return 0


if __name__ == "__main__":
    sys.exit(main())

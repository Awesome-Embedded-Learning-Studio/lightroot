"""Run with python3 tests/assembly.py /absolute/path/to/lightroot [--ext2]."""

import argparse
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tarfile
import tempfile
import unittest


class AssemblyCase(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(prefix="lightroot-assembly-")
        self.addCleanup(temp.cleanup)
        self.cwd = Path(temp.name)
        self.result = self.cwd / "result"
        # Keep the profile away from the inputs to distinguish cwd-relative paths.
        self.profile = self.cwd / "profiles" / "test.toml"
        self.profile.parent.mkdir()
        self.write("localfile", b"local content\n")

    def write(self, name, data, mode=0o644):
        path = self.cwd / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        path.chmod(mode)
        return path

    def invoke(self, settings, expected=0):
        self.profile.write_text("[assemble]\n" + settings + "\n", encoding="utf-8")
        run = subprocess.run([LIGHTROOT, self.profile], cwd=self.cwd, timeout=30,
                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        self.assertEqual(run.returncode, expected, f"{settings}\n{run.stdout}")

    def assemble(self, settings):
        self.invoke('output = "result"\n' + settings)
        report = json.loads((self.result / "verify.json").read_bytes())
        self.assertIs(report["all_pass"], True, report)
        self.assertIsInstance(json.loads((self.result / "build.json").read_bytes()), dict)
        self.assertTrue((self.result / "rootfs.tar").is_file())

    def reject(self, settings):
        self.invoke(settings, expected=1)
        self.assertFalse(os.path.lexists(self.result), settings)


class Assembly(AssemblyCase):
    def test_layered_archive(self):
        original = self.write("base/etc/name", b"base")
        self.write("overlay/etc/name", b"overlay")
        self.write("base/bin/busybox", b"shell", 0o755)
        (self.cwd / "base/init").symlink_to("/bin/sh")
        user_file = self.write("base/home/user/data/file", b"private", 0o640)
        self.write("base/home/user2/file", b"sibling")
        before = user_file.stat()
        self.assemble('''
            layers = ["base", "overlay"]
            directories = ["/tmp"]
            files = { "/etc/foo" = "localfile" }
            links = { "/bin/sh" = "busybox", "/sbin" = "/bin" }
            required = ["/init", "/sbin/sh", "/etc/foo"]
            devices = [
                { path="/dev/tty", type="char", major=4, minor=0, start=0, count=3, mode=0o666 },
                { path="/dev/disk", type="block", major=8, minor=1, mode=0o660 },
            ]
            permissions = [
                { path="/tmp", mode=0o1777 },
                { path="/home/user", uid=1000, gid=1001, recursive=true },
                { path="/home/user/data/file", mode=0o600 },
            ]
        ''')
        self.assertFalse(os.path.lexists(self.result / "rootfs.ext2"))
        with tarfile.open(self.result / "rootfs.tar", "r:") as tar:
            self.assertEqual(tar.getnames().count("./etc/name"), 1)
            self.assertEqual(tar.extractfile("./etc/name").read(), b"overlay")
            self.assertEqual(tar.extractfile("./etc/foo").read(), b"local content\n")
            for path, target in [("./init", "/bin/sh"), ("./bin/sh", "busybox"), ("./sbin", "/bin")]:
                link = tar.getmember(path)
                self.assertTrue(link.issym(), path)
                self.assertEqual(link.linkname, target)
            self.assertTrue(tar.getmember("./tmp").isdir())
            self.assertEqual(tar.getmember("./tmp").mode, 0o1777)
            for name in ("user", "user/data", "user/data/file"):
                entry = tar.getmember("./home/" + name)
                self.assertEqual((entry.uid, entry.gid), (1000, 1001), name)
            self.assertEqual(tar.getmember("./home/user/data/file").mode, 0o600)
            for name in ("./home", "./home/user2", "./home/user2/file"):
                entry = tar.getmember(name)
                self.assertEqual((entry.uid, entry.gid), (0, 0), name)
            for index in range(3):
                tty = tar.getmember(f"./dev/tty{index}")
                self.assertTrue(tty.ischr())
                self.assertEqual((tty.devmajor, tty.devminor, tty.mode), (4, index, 0o666))
            self.assertNotIn("./dev/tty3", tar.getnames())
            disk = tar.getmember("./dev/disk")
            self.assertTrue(disk.isblk())
            self.assertEqual((disk.devmajor, disk.devminor, disk.mode), (8, 1, 0o660))
        self.assertEqual(original.read_bytes(), b"base")
        after = user_file.stat()
        self.assertEqual((after.st_uid, after.st_gid, after.st_mode),
                         (before.st_uid, before.st_gid, before.st_mode))

    def test_files_only(self):
        self.assemble('files = { "/etc/foo" = "localfile" }')
        with tarfile.open(self.result / "rootfs.tar", "r:") as tar:
            self.assertEqual(tar.extractfile("./etc/foo").read(), b"local content\n")

    def test_x86_64_program(self):
        # A static ELF64 header with one executable PT_LOAD, never run on the host.
        header = struct.pack("<16sHHIQQQIHHHHHH", b"\x7fELF\x02\x01\x01", 2, 62, 1,
                             0x400078, 64, 0, 0, 64, 56, 1, 0, 0, 0)
        segment = struct.pack("<IIQQQQQQ", 1, 5, 0, 0x400000, 0, 121, 121, 4096)
        self.write("base/bin/tool", header + segment + b"\xc3", 0o755)
        task = 'layers = ["base"]\nstatic_programs = ["/bin/tool"]\n[target]\n'
        self.reject('output = "result"\n' + task + 'architecture = "arm"')
        self.assemble(task + 'architecture = "x86_64"')

    def test_directory_link_collision(self):
        outside = self.cwd / "outside"
        outside.mkdir()
        (self.cwd / "base").mkdir()
        (self.cwd / "base/etc").symlink_to(outside)
        self.write("overlay/etc/file", b"must not escape")
        for layers in ('["base", "overlay"]', '["overlay", "base"]'):
            with self.subTest(layers=layers):
                self.reject(f'output = "result"\nlayers = {layers}')
                self.assertEqual(list(outside.iterdir()), [])

    def test_other_elf_targets(self):
        # Two synthetic ELF headers with a single executable segment and nonzero entry.
        arm = struct.pack("<16sHHIIIIIHHHHHH", b"\x7fELF\x01\x01\x01", 2, 40, 1,
                          0x10054, 52, 0, 0, 52, 32, 1, 0, 0, 0)
        arm += struct.pack("<IIIIIIII", 1, 0, 0x10000, 0, 88, 88, 5, 4096)
        arm64 = struct.pack("<16sHHIQQQIHHHHHH", b"\x7fELF\x02\x01\x01", 2, 183, 1,
                            0x400078, 64, 0, 0, 64, 56, 1, 0, 0, 0)
        arm64 += struct.pack("<IIQQQQQQ", 1, 5, 0, 0x400000, 0, 124, 124, 4096)
        for arch, data in (("arm", arm), ("aarch64", arm64)):
            self.write("base/bin/tool", data + bytes(4), 0o755)
            self.invoke(f'output="{arch}"\nlayers=["base"]\nprograms=["/bin/tool"]\n'
                        f'[target]\narchitecture="{arch}"')

    def test_invalid_required_files(self):
        self.write("base/bin/tool", b"not an ELF", 0o755)
        for settings in (
            'links = { "/a"="b", "/b"="/a" }\nrequired = ["/a"]',
            'links = { "/bin/sh"="../../bin/tool" }\nrequired = ["/bin/sh"]',
            'required = ["/bin"]',
            'required = ["/missing"]',
            'programs = ["/bin/tool"]\n[target]\narchitecture = "x86_64"',
            'programs = ["/bin/tool"]',
        ):
            with self.subTest(settings=settings):
                self.reject('output = "result"\nlayers = ["base"]\n' + settings)

    def test_invalid_profiles(self):
        self.reject('files = { "/etc/foo" = "localfile" }')
        self.reject('output = "result"\ndirectories = ["/tmp"]')
        for extra in (
            'layres = []',
            'directories = ["/etc/../tmp"]',
            'permissions = [{ path="/etc", mode=0o755, recursive=true }]',
            'permissions = [{ path="/etc", uid=1, typo=true }]',
            'devices = [{ path="/dev/tty", type="char", major=4, minor=0, count=0 }]',
            '[build]\noutput = "other"',
            '[verify]\narchive = "other.tar"',
            '[distribution]\nname = "debian"',
        ):
            with self.subTest(extra=extra):
                self.reject('output = "result"\nfiles = { "/etc/foo" = "localfile" }\n' + extra)

    def test_existing_output(self):
        existing = self.write("result/rootfs.tar", b"keep me")
        self.invoke('output = "result"\nfiles = { "/foo" = "localfile" }', expected=1)
        self.assertEqual(list(self.result.iterdir()), [existing])
        self.assertEqual(existing.read_bytes(), b"keep me")

    def test_output_under_input(self):
        base = self.cwd / "base"
        base.mkdir()
        (self.cwd / "alias").symlink_to(base)
        self.reject('output = "alias/subdir/result"\nlayers = ["base"]')
        self.assertEqual(list(base.iterdir()), [])

    def test_dangling_output(self):
        self.result.symlink_to("missing")
        self.invoke('output = "result"\nfiles = { "/foo" = "localfile" }', expected=1)
        self.assertEqual(os.readlink(self.result), "missing")
        self.assertFalse(os.path.lexists(self.cwd / "missing"))


class Ext2(AssemblyCase):
    def test_image(self):
        for tool in ("mkfs.ext2", "e2fsck", "debugfs"):
            if not shutil.which(tool):
                self.skipTest(f"{tool} is not installed")
        # Older mkfs.ext2 accepts -d only for directories. Probe independently of lightroot.
        with tarfile.open(self.cwd / "probe.tar", "w") as tar:
            tar.add(self.cwd / "localfile", arcname="localfile")
        probe = subprocess.run(["mkfs.ext2", "-q", "-F", "-d", "probe.tar", "probe.ext2", "16M"],
                               cwd=self.cwd, capture_output=True, text=True, timeout=30)
        if probe.returncode:
            self.skipTest(f"mkfs.ext2 tar import unavailable: {probe.stderr.strip()}")
        self.write("stamp.py", b"import sys\nwith open(sys.argv[1], 'r+b') as f:\n    f.seek(512)\n    f.write(b'custom')\n")
        self.assemble('''
            files = { "/etc/foo" = "localfile" }
            [ext2]
            size_mib = 16
            inodes = 1024
            block_size = 2048
            features = "none"
            [hooks.post_image]
            interpreter = ["python3", "-IB"]
            script = "stamp.py"
        ''')
        image = self.result / "rootfs.ext2"
        self.assertEqual(image.stat().st_size, 16 * 1024 * 1024)
        with image.open("rb") as stream:
            stream.seek(512)
            self.assertEqual(stream.read(6), b"custom")
            stream.seek(1024)
            self.assertEqual(int.from_bytes(stream.read(4), "little"), 1024)
            stream.seek(1024 + 24)
            self.assertEqual(int.from_bytes(stream.read(4), "little"), 1)
        subprocess.run(["e2fsck", "-fn", image], cwd=self.cwd, check=True, timeout=30)
        data = subprocess.check_output(["debugfs", "-R", "cat /etc/foo", image],
                                       cwd=self.cwd, timeout=30)
        self.assertEqual(data, b"local content\n")
        # A failed or destructive postprocessor must never publish a partial directory.
        for script in (b"raise SystemExit(3)", b"import sys\nopen(sys.argv[1], 'wb').close()"):
            self.write("stamp.py", script)
            self.invoke('''
                output = "failed"
                files = { "/etc/foo" = "localfile" }
                [ext2]
                size_mib = 16
                inodes = 1024
                [hooks.post_image]
                interpreter = ["python3", "-IB"]
                script = "stamp.py"
            ''', expected=1)
            self.assertFalse((self.cwd / "failed").exists())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("lightroot", type=Path)
    parser.add_argument("--ext2", action="store_true", help="run only the optional ext2 test")
    args = parser.parse_args()
    LIGHTROOT = args.lightroot.resolve(strict=True)
    unittest.main(argv=[__file__, "Ext2" if args.ext2 else "Assembly"], verbosity=2)

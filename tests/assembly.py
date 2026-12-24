"""Run with python3 tests/assembly.py /absolute/path/to/lightroot [--ext2]."""

import argparse
import hashlib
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
        self.assertFalse(os.path.lexists(self.result / "rootfs"))
        with tarfile.open(self.result / "rootfs.tar", "r:") as tar:
            self.assertEqual(tar.extractfile("./etc/foo").read(), b"local content\n")

    def test_update_base_archive(self):
        self.write("system/usr/bin/app", b"old", 0o755)
        self.write("system/usr/bin/helper", b"keep" * 20000, 0o755)
        self.write("system/etc/empty", b"")
        self.invoke('''
            output = "original"
            layers = ["system"]
            links = { "/init" = "/usr/bin/app", "/usr/bin/alias" = "../bin/helper" }
            devices = [
                { path="/dev/console", type="char", major=5, minor=1, gid=5, mode=0o620 },
                { path="/dev/sda", type="block", major=8, minor=0, gid=6, mode=0o660 },
            ]
            permissions = [
                { path="/usr/bin", uid=123, gid=456, mode=0o2750 },
                { path="/usr/bin/helper", uid=234, gid=567, mode=0o4755 },
                { path="/usr/bin/alias", uid=345, gid=678 },
            ]
        ''')
        original = self.cwd / "original/rootfs.tar"
        before = original.read_bytes()
        # Re-assembly without other inputs must preserve even the archive metadata.
        self.invoke('output = "copy"\nbase_archive = "original/rootfs.tar"')
        self.assertEqual((self.cwd / "copy/rootfs.tar").read_bytes(), before)
        self.write("app/usr/bin/app", b"new", 0o750)
        self.write("app/usr/bin/new", b"added", 0o755)
        self.assemble('''
            base_archive = "original/rootfs.tar"
            layers = ["app"]
            required = ["/init", "/usr/bin/alias", "/usr/bin/new"]
            permissions = [{ path="/etc", mode=0o711 }]
        ''')
        self.assertEqual(original.read_bytes(), before)
        with tarfile.open(self.result / "rootfs.tar") as tar:
            self.assertEqual(tar.extractfile("./usr/bin/app").read(), b"new")
            self.assertEqual(tar.getmember("./usr/bin/app").mode, 0o750)
            self.assertEqual(tar.extractfile("./usr/bin/new").read(), b"added")
            self.assertEqual(tar.extractfile("./usr/bin/helper").read(), b"keep" * 20000)
            self.assertEqual(tar.getmember("./etc").mode, 0o711)
            self.assertEqual(tar.getmember("./init").linkname, "/usr/bin/app")
            alias = tar.getmember("./usr/bin/alias")
            self.assertEqual((alias.linkname, alias.uid, alias.gid), ("../bin/helper", 345, 678))
            for path, expected in (("./usr/bin", (123, 456, 0o2750)),
                                   ("./usr/bin/helper", (234, 567, 0o4755))):
                member = tar.getmember(path)
                self.assertEqual((member.uid, member.gid, member.mode), expected)
            for path, expected in (("./dev/console", (tarfile.CHRTYPE, 5, 1, 5, 0o620)),
                                   ("./dev/sda", (tarfile.BLKTYPE, 8, 0, 6, 0o660))):
                dev = tar.getmember(path)
                self.assertEqual((dev.type, dev.devmajor, dev.devminor, dev.gid, dev.mode), expected)

    def test_reject_unsafe_base_archive(self):
        outside = self.write("outside/sentinel", b"untouched")
        profile = 'output="result"\nbase_archive="base.tar"\nexport_directory=true'

        def member(name, kind=tarfile.REGTYPE, target=""):
            info = tarfile.TarInfo(name)
            info.type = kind
            info.linkname = target
            return info

        def fixture(*entries):
            with tarfile.open(self.cwd / "base.tar", "w:") as tar:
                tar.addfile(member(".", tarfile.DIRTYPE))
                for entry in entries:
                    tar.addfile(entry)

        link = member("./link", tarfile.SYMTYPE, str(outside.parent))
        child = member("./link/sentinel")
        for entries in (
            [member(str(outside))], [member("../outside/sentinel")], [member("./a/../b")],
            [member("./a"), member("a")], [member("./a"), member("./a", tarfile.DIRTYPE)],
            [member("./a", tarfile.LNKTYPE, "outside")], [member("./pipe", tarfile.FIFOTYPE)],
            [link, child], [child, link], [member("./link"), child], [child],
        ):
            with self.subTest(entries=entries):
                fixture(*entries)
                self.reject(profile)
                self.assertEqual(outside.read_bytes(), b"untouched")

        fixture(link)
        self.write("app/link/sentinel", b"must not escape")
        self.reject(profile + '\nlayers=["app"]')
        self.assertEqual(outside.read_bytes(), b"untouched")

    def test_reject_damaged_base_archive(self):
        self.write("base/file", b"x" * 1024)
        self.invoke('output="original"\nlayers=["base"]')
        original = self.cwd / "original/rootfs.tar"
        data = original.read_bytes()
        with tarfile.open(original) as tar:
            info = tar.getmember("./file")
            end = info.offset_data + info.size
        for name, broken in (("checksum", b"!" + data[1:]), ("partial file", data[:end-512]),
                             ("missing trailer", data[:end]), ("extra tar", data + data)):
            with self.subTest(name=name):
                self.write("broken.tar", broken)
                self.reject('output="result"\nbase_archive="broken.tar"')
        (self.cwd / "alias.tar").symlink_to(original)
        self.reject('output="result"\nbase_archive="alias.tar"')

    def test_export_directory(self):
        outside = self.write("outside", b"untouched", 0o640)
        before = outside.stat()
        self.write("base/bin/busybox", b"tool" * 20000)
        self.write("base/empty", b"")
        (self.cwd / "base/external").symlink_to(outside)
        self.assemble('''
            export_directory = true
            layers = ["base"]
            directories = ["/tmp"]
            files = { "/etc/foo" = "localfile" }
            links = { "/bin/sh" = "busybox", "/init" = "/bin/sh" }
            required = ["/init"]
            devices = [{ path="/dev/console", type="char", major=5, minor=1 }]
            permissions = [
                { path="/bin/busybox", mode=0o6755, uid=123, gid=456 },
                { path="/external", uid=123, gid=456 },
                { path="/tmp", mode=0o1777 },
                { path="/bin", mode=0o555 },
            ]
        ''')
        root = self.result / "rootfs"
        self.assertEqual((root / "bin/busybox").read_bytes(), b"tool" * 20000)
        self.assertEqual((root / "empty").read_bytes(), b"")
        self.assertEqual((root / "etc/foo").read_bytes(), b"local content\n")
        self.assertEqual(os.readlink(root / "bin/sh"), "busybox")
        self.assertEqual(os.readlink(root / "init"), "/bin/sh")
        self.assertEqual(os.readlink(root / "external"), str(outside))
        self.assertEqual(outside.stat(), before)
        self.assertFalse(os.path.lexists(root / "dev/console"))
        self.assertEqual((root / "tmp").stat().st_mode & 0o7777, 0o1777)
        self.assertEqual((root / "bin").stat().st_mode & 0o7777, 0o555)
        tool = (root / "bin/busybox").stat()
        self.assertEqual(tool.st_mode & 0o7777, 0o755)
        for info in (tool, (root / "external").lstat()):
            if os.geteuid() == 0:
                self.assertEqual((info.st_uid, info.st_gid), (123, 456))
            else:
                self.assertEqual(info.st_uid, os.geteuid())
        with tarfile.open(self.result / "rootfs.tar") as tar:
            self.assertTrue(tar.getmember("./dev/console").ischr())
            self.assertEqual(tar.getmember("./bin/busybox").mode, 0o6755)
        record = json.loads((self.result / "build.json").read_bytes())
        export = record["artifacts"]["rootfs"]
        self.assertEqual(export["entries"], record["entries"] - 1)
        self.assertEqual(export["skipped_devices"], 1)
        self.assertEqual(export["stripped_setid"], 1)
        self.assertIs(export["ownership_preserved"], os.geteuid() == 0)

    def test_export_requires_successful_verification(self):
        self.reject('''
            output = "result"
            export_directory = true
            files = { "/etc/foo" = "localfile" }
            required = ["/missing"]
        ''')

    def test_package_preserves_existing_leaves_only(self):
        self.write("base/bin/ls", b"full tool", 0o755)
        (self.cwd / "base/bin/dir").symlink_to("ls")
        self.write("base/bin/cat", b"original")
        source = self.write("tool", b"unpatched\n")
        patch = self.write("tool.patch", b"--- a/tool\n+++ b/tool\n@@ -1 +1 @@\n-unpatched\n+patched\n")
        archive = self.cwd / "tool.tar.gz"
        with tarfile.open(archive, "w:gz") as tar:
            tar.add(source, arcname="tool-1/tool")
        data = archive.read_bytes()
        self.write("tool.toml", f'''
            [source]
            directory = "tool-1"
            bytes = {len(data)}
            sha256 = "{hashlib.sha256(data).hexdigest()}"
            [package]
            name = "tool"
            version = "1"
            preserve_existing = true
            patches = ["tool.patch"]
            install = [
                ["mkdir", "{{destdir}}/bin"],
                ["cp", "tool", "{{destdir}}/bin/tool"],
                ["cp", "tool", "{{destdir}}/bin/dir"],
                ["ln", "-s", "tool", "{{destdir}}/bin/ls"],
                ["ln", "-s", "tool", "{{destdir}}/bin/cat"],
            ]
        '''.encode())
        self.write("overlay.py", b"""import sys
from pathlib import Path
folder = Path(sys.argv[1]) / 'bin'
folder.mkdir(parents=True)
(folder / 'cat').write_bytes(b'overlay')
""")
        self.assemble('''
            layers = ["base"]
            export_directory = true
            [native]
            packages = [{ recipe="tool.toml", archive="tool.tar.gz" }]
            [hooks.overlay]
            script = "overlay.py"
            interpreter = ["python3", "-IB"]
        ''')
        folder = self.result / "rootfs/bin"
        self.assertEqual((folder / "ls").read_bytes(), b"full tool")
        self.assertEqual(os.readlink(folder / "dir"), "ls")
        self.assertEqual((folder / "tool").read_bytes(), b"patched\n")
        self.assertEqual((folder / "cat").read_bytes(), b"overlay")
        record = json.loads((self.result / "build.json").read_bytes())
        pkg, = record["packages"]
        self.assertTrue(pkg["preserve_existing"])
        self.assertFalse(pkg["host"])
        self.assertFalse(pkg["staging"])
        self.assertEqual(pkg["patches"], [{"path": str(patch),
                                          "sha256": hashlib.sha256(patch.read_bytes()).hexdigest()}])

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
                self.reject(f'output = "result"\nexport_directory = true\nlayers = {layers}')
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
            'export_directory = "true"',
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

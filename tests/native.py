"""Run offline with python3 tests/native.py /absolute/path/to/lightroot."""

import hashlib
import io
import os
from pathlib import Path
import subprocess
import sys
import tarfile
import tempfile
import unittest


INSTALL = """\
import os, sys
from pathlib import Path
dest = Path(sys.argv[1])
assert dest.is_dir() and not list(dest.iterdir())
assert 'LIGHTROOT_TEST_LEAK' not in os.environ
assert all(os.environ[k] for k in ('HOME', 'TMPDIR', 'PATH'))
assert 'LIGHTROOT_ARCH' in os.environ
(dest / 'token').write_text('from dependency')
"""

OVERLAY = """\
[hooks.overlay]
script = 'hook.py'
interpreter = ['python3', '-IB']
inputs = { EXTERNAL_DIR = 'external dir' }
"""


class Native(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(prefix="lightroot native ")
        self.addCleanup(temp.cleanup)
        self.cwd = Path(temp.name)
        self.profile = self.cwd / "profiles/test.toml"
        self.profile.parent.mkdir()
        self.external = self.cwd / "external dir"
        self.external.mkdir()
        self.marker = self.external / "called"
        self.record_install = INSTALL + f"Path({str(self.marker)!r}).touch()\n"
        (self.cwd / "hook.py").write_text("""\
import os, sys
from pathlib import Path
inputs = Path(os.environ['EXTERNAL_DIR'])
(inputs / 'called').touch()
assert inputs.is_absolute() and sys.flags.isolated and sys.dont_write_bytecode
out = Path(sys.argv[-1])
assert out.is_absolute() and not out.exists()
out.mkdir()
(out / 'token').write_bytes((inputs / 'value').read_bytes())
""")

    def package(self, name, settings="", install=INSTALL, build=None, member=None):
        archive = self.cwd / f"{name}.tar.gz"
        files = {"install.py": install}
        if build is not None:
            files["build.py"] = build
        with tarfile.open(archive, "w:gz") as tar:
            for path, script in files.items():
                data = script.encode()
                info = tarfile.TarInfo(f"{name}-1/{path}")
                info.size = len(data)
                tar.addfile(info, io.BytesIO(data))
            if member is not None:
                tar.addfile(member)
        data = archive.read_bytes()
        (self.cwd / f"{name}.toml").write_text(f"""\
[package]
name = '{name}'
version = '1'
install = ['python3', 'install.py', '{{destdir}}']
{settings}
[source]
directory = '{name}-1'
bytes = {len(data)}
sha256 = '{hashlib.sha256(data).hexdigest()}'
""")
        return f"recipe = '{name}.toml', archive = '{archive.name}'"

    def invoke(self, *packages, extra="", output="result", expected=0):
        entries = ", ".join("{" + package + "}" for package in packages)
        self.profile.write_text(f"""\
[assemble]
output = '{output}'
[native]
jobs = 2
cache = 'cache'
packages = [{entries}]
{extra}
""")
        run = subprocess.run([LIGHTROOT, self.profile], cwd=self.cwd, timeout=30,
                             env=dict(os.environ, LIGHTROOT_TEST_LEAK="sentinel"),
                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        self.assertEqual(run.returncode, expected, run.stdout)
        return self.cwd / output

    def reject(self, *packages, extra=""):
        result = self.invoke(*packages, extra=extra, expected=1)
        self.assertFalse(os.path.lexists(result))

    def test_dependencies_argv_and_overlay(self):
        (self.cwd / "local config").write_text("configured")
        (self.external / "value").write_text("overridden")
        app = self.package("paint", settings="""\
depends = ['ink']
configure = ['cp', '{config}', '.config']
build = ['python3', 'build.py', '--jobs={jobs}', 'literal $HOME * $(printf expanded)']
""", build="""\
import os, sys
from pathlib import Path
assert sys.argv[1:] == ['--jobs=2', 'literal $HOME * $(printf expanded)']
token = Path(os.environ['LIGHTROOT_DEPS']) / 'ink/token'
Path('built').write_text(Path('.config').read_text() + ':' + token.read_text())
""", install="""\
import sys
from pathlib import Path
(Path(sys.argv[1]) / 'paint').write_bytes(Path('built').read_bytes())
""")
        result = self.invoke(app + ", config = 'local config'", self.package("ink"), extra=OVERLAY)
        with tarfile.open(result / "rootfs.tar") as tar:
            self.assertEqual(tar.extractfile("./paint").read(), b"configured:from dependency")
            self.assertEqual(tar.extractfile("./token").read(), b"overridden")

    def test_cached_source_without_archive(self):
        self.invoke(self.package("ink"))
        (self.cwd / "ink.tar.gz").unlink()
        result = self.invoke("recipe = 'ink.toml'", output="again")
        with tarfile.open(result / "rootfs.tar") as tar:
            self.assertEqual(tar.extractfile("./token").read(), b"from dependency")

    def test_local_mirror_from_recipe_url(self):
        self.package("ink")
        with (self.cwd / "ink.toml").open("a") as f:
            f.write("url = 'https://example.invalid/releases/ink.tar.gz'\n")
        self.invoke("recipe = 'ink.toml', archive_dir = '.'")

    def test_sdk_layout_and_runtime_selection(self):
        sdk = self.cwd / "compiler.tar.gz"
        with tarfile.open(sdk, "w:gz") as tar:
            for name in ("tools/demo-cc", "target/lib/demo.so.1", "target/lib/demo.so.1.py"):
                info = tarfile.TarInfo("sdk/" + name)
                info.size = 3
                tar.addfile(info, io.BytesIO(b"sdk"))
        data = sdk.read_bytes()
        (self.cwd / "compiler.toml").write_text(f"""\
[source]
directory = 'sdk'
bytes = {len(data)}
sha256 = '{hashlib.sha256(data).hexdigest()}'
[toolchain]
architecture = 'arm'
sysroot = 'target'
cross_prefix = 'tools/demo-'
[runtime]
files = ['lib/*.so.*']
exclude = ['lib/*.py']
links = {{ '/alt/demo.so' = '../lib/demo.so.1' }}
""")
        package = self.package('demo', "build = ['python3','build.py','{sysroot}','{cross}']", build="""\
import os, sys
from pathlib import Path
assert os.environ['LIGHTROOT_ARCH'] == 'arm'
assert (Path(sys.argv[1]) / 'lib/demo.so.1').is_file()
assert Path(sys.argv[2] + 'cc').is_file()
""")
        extra = "toolchain = {recipe='compiler.toml',archive='compiler.tar.gz'}\n[target]\narchitecture="
        self.reject(package, extra=extra + "'x86_64'")
        result = self.invoke(package, extra=extra + "'arm'")
        with tarfile.open(result / 'rootfs.tar') as tar:
            self.assertEqual(tar.extractfile('./alt/demo.so').read(), b'sdk')
            self.assertNotIn('./lib/demo.so.1.py', tar.getnames())
            self.assertNotIn('./tools/demo-cc', tar.getnames())

    def test_existing_output_precedes_commands_and_hook(self):
        existing = self.cwd / "result"
        existing.mkdir()
        (existing / "keep").write_text("untouched")
        (self.external / "value").write_text("unused")
        package = self.package("ink", install=self.record_install)
        self.invoke(package, extra=OVERLAY, expected=1)
        self.assertFalse(self.marker.exists())
        self.assertEqual(list(existing.iterdir()), [existing / "keep"])
        self.assertEqual((existing / "keep").read_text(), "untouched")

    def test_install_failure(self):
        script = self.record_install + "raise SystemExit(9)\n"
        self.reject(self.package("ink", install=script))
        self.assertTrue(self.marker.exists())

    def test_hook_failure(self):
        # Missing external input file: the hook fails after creating its output directory.
        self.reject(self.package("ink"), extra=OVERLAY)
        self.assertTrue(self.marker.exists())

    def test_local_source_integrity(self):
        package = self.package("ink", install=self.record_install)
        recipe = self.cwd / "ink.toml"
        original = recipe.read_text()
        data = (self.cwd / "ink.tar.gz").read_bytes()
        for old, new in ((hashlib.sha256(data).hexdigest(), "0" * 64),
                         (f"bytes = {len(data)}", f"bytes = {len(data) + 1}")):
            with self.subTest(replacement=new):
                recipe.write_text(original.replace(old, new))
                self.reject(package)
                self.assertFalse(self.marker.exists())

    def test_archive_escape(self):
        for kind in (tarfile.REGTYPE, tarfile.SYMTYPE, tarfile.LNKTYPE):
            with self.subTest(kind=kind):
                member = tarfile.TarInfo("ink-1/../../outside" if kind == tarfile.REGTYPE else "ink-1/link")
                member.type = kind
                if kind != tarfile.REGTYPE:
                    member.linkname = "../../outside"
                self.reject(self.package("ink", member=member, install=self.record_install))
                self.assertFalse(self.marker.exists())

    def test_missing_and_cyclic_dependencies(self):
        ink = self.package("ink", "depends = ['paint']", install=self.record_install)
        self.reject(ink)
        self.assertFalse(self.marker.exists())
        self.reject(ink, self.package("paint", "depends = ['ink']", install=self.record_install))
        self.assertFalse(self.marker.exists())

    def test_unknown_fields(self):
        ink = self.package("ink")
        self.reject(ink, extra="jbos = 1")
        self.reject(ink + ", typo = true")
        (self.external / "value").write_text("unused")
        self.reject(ink, extra=OVERLAY + "typo = true")
        self.reject(self.package("ink", "buid = ['true']"))


if __name__ == "__main__":
    LIGHTROOT = Path(sys.argv.pop(1)).resolve(strict=True)
    unittest.main(verbosity=2)

"""Run offline with python3 tests/native.py /absolute/path/to/lightroot."""

import hashlib
import io
import json
import os
from pathlib import Path
import shutil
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

    def test_host_tool_and_staged_library_are_distinct(self):
        tool = self.package("codegen", "host = true", install="""\
import os, sys
from pathlib import Path
assert 'CROSS_COMPILE' not in os.environ
prefix = Path(sys.argv[1]) / 'bin'
prefix.mkdir()
program = prefix / 'generate'
program.write_text('#!/bin/sh\\nprintf generated > output\\n')
program.chmod(0o755)
""")
        lib = self.package("lib", "staging = true", install="""\
import sys
from pathlib import Path
dest = Path(sys.argv[1]) / 'usr'
for name in ('include/demo.h', 'lib/pkgconfig/demo.pc', 'lib/demo.la', 'lib/demo.a',
             'bin/demo-config', 'lib/libdemo.so.1', 'share/demo/data'):
    target = dest / name
    target.parent.mkdir(exist_ok=True, parents=True)
    target.write_text('library')
(dest / 'lib/libdemo.so').symlink_to('libdemo.so.1')
""")
        consumer = self.package("consumer", """\
depends = ['lib', 'codegen']
prepare = [['generate'], ['test', '-s', 'output']]
configure = ['test', '-f', '{staging}/usr/include/demo.h']
post_install = [['test', '-s', '{destdir}/test'], ['test', '-x', '{host}/bin/generate']]
""", install="""\
import os, sys
from pathlib import Path
staging = Path(os.environ['PKG_CONFIG_SYSROOT_DIR'])
assert (staging / 'usr/lib/pkgconfig/demo.pc').exists()
assert not (staging / 'usr/lib/demo.la').exists()
assert all(Path(p).is_relative_to(staging) for p in os.environ['PKG_CONFIG_LIBDIR'].split(':'))
(Path(sys.argv[1]) / 'test').write_bytes(Path('output').read_bytes())
""")
        # Both declaration orders and a sibling sharing the same dependency must work.
        sibling = self.package("sibling", "depends = ['lib']")
        for index, order in enumerate(((lib, tool, consumer, sibling), (consumer, sibling, lib, tool))):
            result = self.invoke(*order, output=f"result{index}")
            with tarfile.open(result / "rootfs.tar") as tar:
                self.assertEqual(tar.extractfile("./test").read(), b"generated")
                self.assertEqual(tar.extractfile("./usr/lib/libdemo.so").read(), b"library")
                self.assertIn("./usr/share/demo/data", tar.getnames())
                for path in ("bin/generate", "usr/include", "usr/lib/pkgconfig", "usr/lib/demo.a",
                             "usr/lib/demo.la", "usr/bin/demo-config"):
                    self.assertNotIn("./" + path, tar.getnames())

    def test_firmware_is_verified_and_not_unpacked(self):
        data = b"firmware\\0data"
        (self.cwd / "raw.bin").write_bytes(data)
        recipe = self.cwd / "firmware.toml"
        config = f"""\
[source]
filename = 'device.bin'
bytes = {len(data)}
sha256 = '{hashlib.sha256(data).hexdigest()}'
[package]
name = 'firmware'
version = '1'
install = ['install', '-Dm644', 'device.bin', '{{destdir}}/lib/firmware/device.bin']
"""
        selection = "recipe='firmware.toml', archive='raw.bin'"
        for invalid in ("../outside", "/absolute", "a/b", "."):
            recipe.write_text(config.replace("filename = 'device.bin'", f"filename = '{invalid}'"))
            self.reject(selection)
        recipe.write_text(config)
        result = self.invoke(selection)
        with tarfile.open(result / 'rootfs.tar') as tar:
            self.assertEqual(tar.extractfile('./lib/firmware/device.bin').read(), data)

    def test_autotools_defaults_and_archive_timestamps(self):
        # No Autotools dependency: emulate a release archive with an executable configure.
        archive = self.cwd / 'release.tar.gz'
        configure = b'''#!/bin/sh
set -e
test "$1" = --prefix=/usr
test "$2" = --sysconfdir=/etc
test "$3" = --localstatedir=/var
test "$4" = "--option=two words"
test configure -nt configure.ac
printf 'all:\\n\\techo yes > built\\ninstall:\\n\\tcp built "$(DESTDIR)/ok"\\n' > Makefile
'''
        with tarfile.open(archive, 'w:gz') as tar:
            for name, data, mtime in [('configure', configure, 100), ('configure.ac', b'', 50)]:
                member = tarfile.TarInfo('release/' + name)
                member.mtime, member.mode, member.size = mtime, 0o755, len(data)
                tar.addfile(member, io.BytesIO(data))
        data = archive.read_bytes()
        (self.cwd / 'release.toml').write_text(f"""\
[source]
directory = 'release'
bytes = {len(data)}
sha256 = '{hashlib.sha256(data).hexdigest()}'
[package]
name = 'release'
version = '1'
autotools = true
configure_args = ['--option=two words']
""")
        result = self.invoke("recipe='release.toml', archive='release.tar.gz'")
        with tarfile.open(result / 'rootfs.tar') as tar:
            self.assertEqual(tar.extractfile('./ok').read(), b'yes\n')

    def test_reject_invalid_roles_commands_and_staging_symlinks(self):
        for invalid in ("host = true\nstaging = true", "host = true\nstrip = true",
                        "prepare = [[]]", "configure_args = ['--disable-doc']",
                        "autotools = true\nconfigure = ['true']"):
            self.reject(self.package('bad', invalid, install=self.record_install))
        target = self.package('target', install=self.record_install)
        self.reject(target, self.package('tool', "host = true\ndepends = ['target']"))
        self.assertFalse(self.marker.exists())
        first = self.package('first', 'staging = true', install=f"""\
from pathlib import Path
import sys
(Path(sys.argv[1]) / 'usr').symlink_to({str(self.external)!r})
""")
        second = self.package('second', 'staging = true', install="""\
from pathlib import Path
import sys
root = Path(sys.argv[1]) / 'usr'
root.mkdir()
(root / 'called').touch()
""")
        self.reject(first, second)
        self.assertFalse(self.marker.exists())

    def test_local_mirror_from_recipe_url(self):
        self.package("ink")
        with (self.cwd / "ink.toml").open("a") as f:
            f.write("url = 'https://example.invalid/releases/ink.tar.gz'\n")
        self.invoke("recipe = 'ink.toml', archive_dir = '.'")

    def test_local_sources_are_private_and_cannot_overlap_outputs(self):
        src = self.cwd / 'recipe/src'
        src.mkdir(parents=True)
        data = src / 'asset'
        data.write_bytes(b'unchanged')
        recipe = self.cwd / 'recipe/test.toml'
        config = """[source]
local = 'src'
[package]
name = 'asset'
version = '1'
prepare = ['touch', '{srcdir}/private']
install = [['cp', 'asset', '{destdir}/asset'], ['cp', 'private', '{destdir}/test']]
"""
        selection = "recipe='recipe/test.toml'"
        for bad in ['../recipe/src', '/tmp', '.', 'missing']:
            recipe.write_text(config.replace("local = 'src'", f"local = '{bad}'"))
            self.reject(selection)
        recipe.write_text(config)
        self.reject(selection + ", archive_dir='foo'")
        self.reject(selection + ", archive='foo'")
        self.invoke(selection, output='recipe/src/out', expected=1)
        self.assertFalse((src / 'out').exists())
        (src / 'link').symlink_to(data)
        self.reject(selection)
        (src / 'link').unlink()
        result = self.invoke(selection)
        self.assertFalse((src / 'private').exists())
        record = json.loads((result / 'build.json').read_bytes())['packages'][0]
        self.assertEqual(record['local_files'], {'asset': hashlib.sha256(b'unchanged').hexdigest()})
        with tarfile.open(result / 'rootfs.tar') as tar:
            self.assertEqual(tar.extractfile('./asset').read(), b'unchanged')

    @unittest.skipUnless(shutil.which('ninja') and shutil.which('cmake'),
                         'Ninja or CMake not installed')
    def test_cmake_host_then_cross_with_separate_build_trees(self):
        # No compiler needed: the cross project checks toolchain selection and consumes
        # a native tool installed from the same source, like Qt's uic/moc.
        sdk = self.cwd / 'sdk.tar.gz'
        with tarfile.open(sdk, 'w:gz') as tar:
            for name in ('sdk/bin/demo-gcc', 'sdk/libc/lib/libexample.so.1'):
                tar.addfile(tarfile.TarInfo(name))
        data = sdk.read_bytes()
        (self.cwd / 'sdk.toml').write_text(f"""[source]
directory='sdk'
bytes={len(data)}
sha256='{hashlib.sha256(data).hexdigest()}'
[toolchain]
architecture='arm'
cross_prefix='bin/demo-'
sysroot='libc'
""")
        src = self.cwd / 'source'
        src.mkdir()
        (src / 'CMakeLists.txt').write_text('''cmake_minimum_required(VERSION 3.20)
project(dummy NONE)
if(NOT CMAKE_BINARY_DIR STREQUAL EXPECT_BUILD OR NOT CMAKE_SOURCE_DIR STREQUAL EXPECT_SOURCE
   OR CMAKE_BINARY_DIR STREQUAL CMAKE_SOURCE_DIR)
    message(FATAL_ERROR "bad build paths")
endif()
if(CMAKE_CROSSCOMPILING)
    if(NOT CMAKE_SYSTEM_PROCESSOR STREQUAL "arm" OR NOT CMAKE_SYSROOT MATCHES "/libc$"
       OR NOT CMAKE_C_COMPILER MATCHES "/demo-gcc$" OR NOT CMAKE_FIND_ROOT_PATH_MODE_PACKAGE STREQUAL "ONLY")
        message(FATAL_ERROR "incorrect toolchain")
    endif()
    find_program(GENERATOR lightroot-codegen REQUIRED)
    install(FILES "${GENERATOR}" DESTINATION lib RENAME result)
    install(FILES CMakeLists.txt DESTINATION lib/cmake/demo)
else()
    install(PROGRAMS CMakeLists.txt DESTINATION bin RENAME lightroot-codegen)
endif()
''')
        for name, role in [('generator', 'host=true'), ('consumer', "staging=true\ndepends=['generator']")]:
            (self.cwd / f'{name}.toml').write_text(f"""[source]
local='source'
[package]
name='{name}'
version='1'
{role}
cmake=true
configure_args=['-DEXPECT_BUILD={{builddir}}', '-DEXPECT_SOURCE={{srcdir}}']
""")
        result = self.invoke("recipe='consumer.toml'", "recipe='generator.toml'",
                             extra="toolchain={recipe='sdk.toml',archive='sdk.tar.gz'}\n[target]\narchitecture='arm'")
        self.assertEqual(list(src.iterdir()), [src / 'CMakeLists.txt'])
        with tarfile.open(result / 'rootfs.tar') as tar:
            self.assertEqual(tar.extractfile('./usr/lib/result').read(), (src / 'CMakeLists.txt').read_bytes())
            self.assertNotIn('./usr/lib/cmake', tar.getnames())
            self.assertNotIn('./bin/lightroot-codegen', tar.getnames())

    def test_cmake_rejects_other_configure_drivers(self):
        for extra in ("configure=['true']", "autotools=true"):
            self.reject(self.package('bad', 'cmake=true\n' + extra, install=self.record_install))
        self.assertFalse(self.marker.exists())

    def test_runtime_selection_keeps_plugin_and_library_not_host_wrappers(self):
        toolkit = self.package('toolkit', """\
staging = true
runtime_files = ['usr/lib/libGui.so.6*', 'usr/lib/plugins/platforms/*.so']
""", install="""\
from pathlib import Path
import sys
dest = Path(sys.argv[1]) / 'usr'
for file in ['bin/wrapper', 'lib/cmake/Gui/config.cmake', 'lib/libGui.so.6.0',
             'lib/plugins/platforms/display.so', 'lib/plugins/platforms/nested/extra.so']:
    path = dest / file
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(file)
(dest / 'lib/libGui.so.6').symlink_to('libGui.so.6.0')
""")
        app = self.package('app', """\
depends = ['toolkit']
prepare = [['test', '-s', '{staging}/usr/lib/cmake/Gui/config.cmake'],
           ['test', '-f', '{staging}/usr/bin/wrapper']]
""")
        result = self.invoke(app, toolkit, output='selected')
        with tarfile.open(result / 'rootfs.tar') as tar:
            self.assertEqual(tar.extractfile('./usr/lib/libGui.so.6').read(), b'lib/libGui.so.6.0')
            self.assertIn('./usr/lib/plugins/platforms/display.so', tar.getnames())
            self.assertNotIn('./usr/lib/plugins/platforms/nested', tar.getnames())
            self.assertNotIn('./usr/bin/wrapper', tar.getnames())
            self.assertNotIn('./usr/lib/cmake', tar.getnames())
        for invalid in ("runtime_files=['token']", "staging=true\nruntime_files=[]",
                        "staging=true\nruntime_files=['../token']",
                        "staging=true\nruntime_files=['absent/*']"):
            self.reject(self.package('invalid', invalid))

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

"""Offline package cache tests: python3 tests/cache.py /absolute/path/to/lightroot."""

import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tarfile
import tempfile
import unittest


# Keep the execution log outside the recipe trees. A hit must skip the command,
# not merely report the same key after rebuilding the package.
INSTALL = """\
import os, subprocess, sys
from pathlib import Path
dest, workspace, host, staging = map(Path, sys.argv[1:5])
deps = Path(os.environ['LIGHTROOT_DEPS'])
with (workspace / 'ran').open('a') as log:
    print(sys.argv[5], file=log)

def put(name, value):
    path = dest / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(value)
    return path
"""


class PackageCache(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(prefix='lightroot cache ')
        self.addCleanup(temp.cleanup)
        self.cwd = Path(temp.name)
        self.cache = self.cwd / 'cache/packages-v1'
        self.packages = {}
        self.sequence = 0

    def package(self, name, script, settings='', config=False):
        recipe = self.cwd / name
        (recipe / 'src').mkdir(parents=True)
        (recipe / 'src/install.py').write_text(INSTALL + script)
        config_arg = ", '{config}'" if config else ''
        (recipe / 'package.toml').write_text(f"""\
[source]
local = 'src'
[package]
name = '{name}'
version = '1'
{settings}
install = ['python3', '-IB', 'install.py', '{{destdir}}', {json.dumps(str(self.cwd))},
           '{{host}}', '{{staging}}', '{name}'{config_arg}]
""")
        selection = f"recipe = '{name}/package.toml'"
        if config:
            selection += ", config = 'board.config'"
        self.packages[name] = '{' + selection + '}'
        return recipe

    def build(self, *rebuilt, fail=False):
        self.sequence += 1
        self.output = self.cwd / f'out-{self.sequence}'
        profile = self.cwd / 'profile.toml'
        profile.write_text(f"""\
[assemble]
output = '{self.output.name}'
[native]
package_cache = true
cache = 'cache'
packages = [{', '.join(self.packages.values())}]
""")
        log = self.cwd / 'ran'
        log.write_text('')
        result = subprocess.run([LIGHTROOT, profile], cwd=self.cwd, timeout=30, text=True,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self.assertEqual(result.returncode, 1 if fail else 0, result.stdout)
        self.assertCountEqual(log.read_text().splitlines(), rebuilt, result.stdout)
        if fail:
            self.assertFalse(os.path.lexists(self.output))
            return
        records = json.loads((self.output / 'build.json').read_bytes())['packages']
        self.assertCountEqual([item['name'] for item in records], self.packages.keys())
        keys = {}
        for item in records:
            name = item['name']
            self.assertIs(item['cache_hit'], name not in rebuilt, name)
            self.assertRegex(item['cache_key'], r'^[0-9a-f]{64}$')
            keys[name] = item['cache_key']
        return keys

    def test_cached_layers_and_transitive_dependency_isolation(self):
        # These unrelated packages are built before the application, and their
        # cached layers are restored again on subsequent builds.
        self.package('other-tool', "put('bin/hidden-generator', 'hidden').chmod(0o755)", 'host=true')
        self.package('other-lib', "put('usr/include/hidden.h', 'hidden')\nput('hidden', 'other')",
                     'staging=true')
        self.package('tool', r"""
put('bin/lr-generate', '#!/bin/sh\necho generated\n').chmod(0o755)
""", 'host=true')
        self.package('lib', """
put('usr/include/demo.h', 'header')
put('usr/lib/demo', 'library')
""", 'staging=true')
        self.package('bridge', "put('bridge', 'direct')", "depends=['lib', 'tool']")
        app = self.package('app', """
import shutil
assert (host / 'bin/lr-generate').is_file()
assert not (host / 'bin/hidden-generator').exists()
assert shutil.which('hidden-generator') is None
assert not (staging / 'usr/include/hidden.h').exists()
assert not (deps / 'other-lib').exists() and not (deps / 'other-tool').exists()
assert Path(os.environ['PKG_CONFIG_SYSROOT_DIR']) == staging
put('app', ':'.join([subprocess.check_output(['lr-generate'], text=True).strip(),
                     (staging / 'usr/include/demo.h').read_text(),
                     (deps / 'lib/usr/lib/demo').read_text(),
                     (deps / 'bridge/bridge').read_text(), Path('tag').read_text()]))
""", "depends=['bridge']")
        tag = app / 'src/tag'
        previous = None
        for value, rebuilt in [('a', tuple(self.packages)), ('a', ()), ('b', ('app',))]:
            with self.subTest(output=self.sequence + 1):
                tag.write_text(value)
                keys = self.build(*rebuilt)
                if not rebuilt:
                    self.assertEqual(keys, previous)
                previous = keys
                with tarfile.open(self.output / 'rootfs.tar') as tar:
                    self.assertEqual(tar.extractfile('./app').read(),
                                     f'generated:header:library:direct:{value}'.encode())
                    self.assertEqual(tar.extractfile('./usr/lib/demo').read(), b'library')
                    self.assertEqual(tar.extractfile('./hidden').read(), b'other')
                    for path in ('./usr/include/demo.h', './bin/lr-generate', './bin/hidden-generator'):
                        self.assertNotIn(path, tar.getnames())

    def test_each_input_invalidates_only_its_consumers(self):
        lib = self.package('lib', """
put('value', ''.join(path.read_text().strip() for path in
                     [Path('input'), Path('configured'), Path('patched'), Path(sys.argv[6])]))
""", """
patches = ['fix.patch']
configure = ['sh', '-c', 'printf r0 > configured']
post_install = ['python3', '-IB', '{recipe}/foo/finish.py', '{recipe}/foo/data', '{destdir}/value']
""", config=True)
        (lib / 'src/input').write_text('s0')
        (lib / 'src/patched').write_text('original\n')
        (lib / 'fix.patch').write_text('--- a/patched\n+++ b/patched\n@@ -1 +1 @@\n-original\n+p0\n')
        (self.cwd / 'board.config').write_text('b0')
        (lib / 'foo').mkdir()
        (lib / 'foo/data').write_text('d0')
        (lib / 'foo/finish.py').write_text("""\
from pathlib import Path
import sys
data, value = map(Path, sys.argv[1:])
value.write_text(value.read_text() + data.read_text() + 'f0')
""")
        self.package('middle', "put('copy', (deps / 'lib/value').read_text())", "depends=['lib']")
        self.package('app', "put('result', (deps / 'middle/copy').read_text())", "depends=['middle']")
        self.package('independent', "put('other', 'untouched')")
        keys = self.build(*self.packages)
        (lib / 'foo/unused').write_text('not a command input')
        self.assertEqual(self.build(), keys)
        expected = 's0r0p0b0d0f0'
        for path, token in [(lib / 'src/input', 's'), (lib / 'package.toml', 'r'),
                            (lib / 'fix.patch', 'p'), (self.cwd / 'board.config', 'b'),
                            (lib / 'foo/data', 'd'), (lib / 'foo/finish.py', 'f')]:
            with self.subTest(input=path.name):
                path.write_text(path.read_text().replace(token + '0', token + '1'))
                expected = expected.replace(token + '0', token + '1')
                new = self.build('lib', 'middle', 'app')
                self.assertEqual({name for name in keys if new[name] != keys[name]},
                                 {'lib', 'middle', 'app'})
                keys = new
                with tarfile.open(self.output / 'rootfs.tar') as tar:
                    self.assertEqual(tar.extractfile('./result').read(), expected.encode())
        self.assertEqual(self.build(), keys)

    def test_corrupt_installations_are_rebuilt_and_repaired(self):
        self.package('tool', "put('bin/tool', 'host')", 'host=true')
        self.package('lib', "put('usr/include/lib.h', 'header')\nput('payload', 'runtime')",
                     'staging=true')
        keys = self.build('tool', 'lib')
        for name, layer, file in [('tool', 'host', 'bin/tool'), ('lib', 'staging', 'usr/include/lib.h'),
                                  ('lib', 'runtime', 'payload')]:
            with self.subTest(layer=layer):
                path = self.cache / keys[name] / layer / file
                original = path.read_bytes()
                self.assertTrue(original)
                path.write_bytes(bytes([original[0] ^ 1]) + original[1:])
                self.assertEqual(self.build(name), keys)
                self.assertEqual(path.read_bytes(), original)
                self.assertEqual(self.build(), keys)
                with tarfile.open(self.output / 'rootfs.tar') as tar:
                    self.assertEqual(tar.extractfile('./payload').read(), b'runtime')

    def test_runtime_rejects_changed_file_type_and_unlisted_files(self):
        self.package('asset', "put('asset', 'original')")
        keys = self.build('asset')
        runtime = self.cache / keys['asset'] / 'runtime'
        entry = runtime / 'asset'
        outside = self.cwd / 'outside'
        # A check that follows links would still see the expected file digest.
        outside.write_bytes(entry.read_bytes())
        entry.unlink()
        entry.symlink_to(outside)
        self.assertEqual(self.build('asset'), keys)
        self.assertFalse(entry.is_symlink())
        self.assertEqual(outside.read_bytes(), b'original')
        self.assertEqual(self.build(), keys)

        extra = runtime / 'unexpected'
        extra.write_text('not installed by the package')
        self.assertEqual(self.build('asset'), keys)
        self.assertFalse(os.path.lexists(extra))
        self.assertEqual(self.build(), keys)
        with tarfile.open(self.output / 'rootfs.tar') as tar:
            self.assertNotIn('./unexpected', tar.getnames())
            self.assertTrue(tar.getmember('./asset').isfile())
            self.assertEqual(tar.extractfile('./asset').read(), b'original')

    def test_failed_install_is_not_published(self):
        self.package('flaky', """
put('payload', 'partial')
if not (workspace / 'retry').exists():
    sys.exit(9)
put('payload', 'complete')
""")
        self.build('flaky', fail=True)
        self.assertFalse(any(re.fullmatch('[0-9a-f]{64}', p.name) for p in self.cache.glob('*')))
        # Retry the exact same inputs after a transient failure.
        (self.cwd / 'retry').touch()
        keys = self.build('flaky')
        self.assertEqual(self.build(), keys)
        with tarfile.open(self.output / 'rootfs.tar') as tar:
            self.assertEqual(tar.extractfile('./payload').read(), b'complete')

    def test_concurrent_builds_publish_one_complete_installation(self):
        self.package('parallel', "put('value', 'ready')")
        profile = self.cwd / 'profile.toml'
        profile.write_text(f"""[assemble]
output = 'unused'
[native]
cache = 'cache'
package_cache = true
packages = [{self.packages['parallel']}]
""")

        def start(name):
            return subprocess.Popen([LIGHTROOT, '--output', name, profile], cwd=self.cwd,
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)

        with start('one') as first, start('two') as second:
            for run in (first, second):
                text, _ = run.communicate(timeout=30)
                self.assertEqual(run.returncode, 0, text)
        self.assertEqual((self.cwd / 'ran').read_text(), 'parallel\n')
        hits = []
        for name in ('one', 'two'):
            root = self.cwd / name
            hits.append(json.loads((root / 'build.json').read_text())['packages'][0]['cache_hit'])
            with tarfile.open(root / 'rootfs.tar') as tar:
                self.assertEqual(tar.extractfile('./value').read(), b'ready')
        self.assertCountEqual(hits, [False, True])

    def test_permissions_link_target_and_private_work_copy(self):
        self.package('asset', """\
put('a', 'original').chmod(0o755)
put('b', 'other')
(dest / 'link').symlink_to('a')
""")
        keys = self.build('asset')
        runtime = self.cache / keys['asset'] / 'runtime'
        (runtime / 'a').chmod(0o644)
        self.build('asset')
        self.assertEqual((runtime / 'a').stat().st_mode & 0o777, 0o755)
        (runtime / 'link').unlink()
        (runtime / 'link').symlink_to('b')
        self.build('asset')
        self.assertEqual(os.readlink(runtime / 'link'), 'a')
        self.package('consumer', """\
(deps / 'asset/a').write_text('private change')
put('done', 'ok')
""", "depends=['asset']")
        self.build('consumer')
        self.assertEqual((runtime / 'a').read_text(), 'original')
        with tarfile.open(self.output / 'rootfs.tar') as tar:
            self.assertEqual(tar.extractfile('./a').read(), b'original')
        self.build()
        with tarfile.open(self.output / 'rootfs.tar') as tar:
            self.assertEqual(tar.extractfile('./a').read(), b'original')


if __name__ == '__main__':
    LIGHTROOT = Path(sys.argv.pop(1)).resolve(strict=True)
    unittest.main(verbosity=2)

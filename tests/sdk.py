"""Small offline SDK export fixtures. No ARM compiler or Qt installation required."""

import hashlib
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tarfile
import tempfile
import unittest


class Sdk(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(prefix='lightroot kit ')
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        archive = self.root / 'sdk.tar'
        with tarfile.open(archive, 'w') as tar:
            for name in ('bin/arm-gcc', 'bin/arm-g++', 'libc/lib/libc.so.6'):
                member = tarfile.TarInfo('gnu/' + name)
                member.mode = 0o755
                member.size = 3
                tar.addfile(member, io.BytesIO(b'sdk'))
        (self.root / 'compiler.toml').write_text(f"""[source]
directory='gnu'
bytes={archive.stat().st_size}
sha256='{hashlib.sha256(archive.read_bytes()).hexdigest()}'
[toolchain]
architecture='arm'
cross_prefix='bin/arm-'
sysroot='libc'
cflags=['-mcpu=cortex-a7']
[runtime]
files=['lib/*.so.*']
""")
        (self.root / 'src').mkdir()
        (self.root / 'src/data').write_text('test')
        (self.root / 'lib.toml').write_text("""[source]
local='src'
[package]
name='lib'
version='1'
staging=true
install=[['install','-Dm644','data','{destdir}/usr/include/example.h'],
         ['install','-Dm644','data','{destdir}/lib/libexample.so.1'],
         ['mkdir','-p','{destdir}/usr/lib'],
         ['ln','-s','/lib/libexample.so.1','{destdir}/usr/lib/libexample.so']]
""")
        (self.root / 'host.toml').write_text("""[source]
local='src'
[package]
name='host-tool'
version='1'
host=true
install=['install','-Dm755','data','{destdir}/bin/generator']
""")

    def invoke(self, *args, native='', compiler=True, success=True):
        tool = "toolchain={recipe='compiler.toml',archive='sdk.tar'}" if compiler else ''
        (self.root / 'profile.toml').write_text(f"""[target]
architecture='arm'
[native]
cache='cache'
package_cache=true
{native}
{tool}
packages=[{{recipe='lib.toml'}},{{recipe='host.toml'}}]
[assemble]
output='default'
""")
        result = subprocess.run([LIGHTROOT, *args, 'profile.toml'], cwd=self.root,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=30)
        self.assertEqual(result.returncode, 0 if success else 1, result.stdout)

    def test_directory_archive_and_cache_restore(self):
        self.invoke(native='export_sdk=true')
        self.assertFalse((self.root / 'default/sdk.tar.gz').exists())
        self.invoke('--output', 'warm', '--sdk')
        root = self.root / 'warm'
        build = json.loads((root / 'build.json').read_bytes())
        self.assertTrue(all(pkg['cache_hit'] for pkg in build['packages']))
        self.assertEqual((self.root / 'default/rootfs.tar').read_bytes(), (root / 'rootfs.tar').read_bytes())
        sdk = root / 'sdk'
        self.assertEqual((sdk / 'sdk.json').read_bytes(), (self.root / 'default/sdk/sdk.json').read_bytes())
        self.assertNotIn(str(self.root), (sdk / 'sdk.json').read_text())
        self.assertTrue(os.access(sdk / 'host/bin/generator', os.X_OK))
        self.assertTrue((sdk / 'staging/usr/include/example.h').is_file())
        link = sdk / 'staging/usr/lib/libexample.so'
        self.assertEqual(link.resolve(strict=True), sdk / 'staging/lib/libexample.so.1')
        with tarfile.open(root / 'rootfs.tar') as tar:
            self.assertEqual(tar.getmember('./usr/lib/libexample.so').linkname, '/lib/libexample.so.1')
            self.assertNotIn('./usr/include/example.h', tar.getnames())
            self.assertNotIn('./bin/generator', tar.getnames())
        with tarfile.open(root / 'sdk.tar.gz') as tar:
            self.assertTrue(tar.getmember('sdk/cmake/lightroot-toolchain.cmake').isfile())
            self.assertEqual(tar.extractfile('sdk/host/bin/generator').read(), b'test')
        subprocess.run(['bash', '-ec', 'source "$1/environment-setup"\n'
                        'test "$CC" = "$1/toolchain/bin/arm-gcc"\n'
                        'test "$PKG_CONFIG_SYSROOT_DIR" = "$1/staging"', 'test', sdk], check=True)
        self.invoke('--output', 'warm', '--sdk', success=False)

    def test_reject_invalid_export_options(self):
        self.invoke('--sdk', compiler=False, success=False)
        self.invoke(native='export_sdk=true', compiler=False, success=False)
        self.invoke(native='sdk_archive=true', success=False)
        self.assertFalse((self.root / 'default').exists())

    def test_runtime_hit_avoids_compiler_but_export_requires_it(self):
        self.invoke()
        build = json.loads((self.root / 'default/build.json').read_bytes())
        self.assertFalse(build['toolchain']['runtime_cache_hit'])
        digest = build['toolchain']['source_sha256']
        # An unchanged runtime can be assembled without either source archive.
        (self.root / 'sdk.tar').unlink()
        (self.root / 'cache' / digest).unlink()
        self.invoke('--output', 'runtime-only')
        again = json.loads((self.root / 'runtime-only/build.json').read_bytes())
        self.assertTrue(again['toolchain']['runtime_cache_hit'])
        self.assertEqual(again['artifacts']['rootfs.tar'], build['artifacts']['rootfs.tar'])
        self.invoke('--sdk', '--output', 'missing', success=False)
        self.assertFalse((self.root / 'missing').exists())

    def test_sdk_flags_invalidate_target_and_runtime(self):
        self.invoke()
        compiler = self.root / 'compiler.toml'
        compiler.write_text(compiler.read_text().replace('cortex-a7', 'cortex-a9'))
        self.invoke('--output', 'changed')
        record = json.loads((self.root / 'changed/build.json').read_bytes())
        self.assertFalse(record['toolchain']['runtime_cache_hit'])
        self.assertFalse(next(pkg['cache_hit'] for pkg in record['packages'] if not pkg['host']))


if __name__ == '__main__':
    LIGHTROOT = Path(sys.argv.pop(1)).resolve(strict=True)
    unittest.main(verbosity=2)

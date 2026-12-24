"""Exercise the real CMake dependency code without contacting upstream servers."""

import hashlib
from http.server import BaseHTTPRequestHandler, HTTPServer
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import unittest


ROOT = Path(__file__).resolve().parents[1]
CMAKE = sys.argv.pop(1) if len(sys.argv) > 1 else 'cmake'


class Headers(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(dir=Path.cwd())
        self.addCleanup(tmp.cleanup)
        self.work = Path(tmp.name)

    def configure(self, build, *args, source=ROOT, success=True):
        # Block accidental external requests, including when the test machine has a proxy.
        env = os.environ.copy()
        for key in ('http_proxy', 'https_proxy', 'HTTP_PROXY', 'HTTPS_PROXY'):
            env[key] = 'http://127.0.0.1:1'
        env['NO_PROXY'] = env['no_proxy'] = '127.0.0.1'
        run = subprocess.run([CMAKE, '-S', source, '-B', self.work / build, *args],
                             env=env, capture_output=True, text=True, timeout=35)
        output = run.stdout + run.stderr
        self.assertEqual(run.returncode == 0, success, output)
        return output

    def test_offline_and_download_only(self):
        include = self.work / 'vendor headers'
        for header in ('json.hpp', 'toml++/toml.hpp', 'spdlog/spdlog.h',
                       'spdlog/sinks/stdout_color_sinks.h', 'spdlog/fmt/bundled/format.h'):
            path = include / header
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text('#pragma once\n')
        options = ['-DBUILD_TESTING=OFF', '-DCMAKE_DISABLE_FIND_PACKAGE_nlohmann_json=ON',
                   '-DCMAKE_DISABLE_FIND_PACKAGE_tomlplusplus=ON', '-DCPM_SOURCE_CACHE=OFF']
        local = {name: f'-D{name}_INCLUDE_DIR={include}' for name in ('JSON', 'TOML', 'SPDLOG')}
        offline = [*options, '-DLIGHTROOT_FETCH_DEPS=OFF']
        self.configure('local', *offline, *local.values())
        for missing in local:
            with self.subTest(missing=missing):
                other = [value for name, value in local.items() if name != missing]
                log = self.configure('missing-' + missing, *offline, *other, success=False)
                self.assertIn(f'-D{missing}_INCLUDE_DIR', log)

        # The local CPM override substitutes a sentinel CMakeLists for the real release.
        # Removing DOWNLOAD_ONLY must cause a configure failure, even without a build.
        prefix = self.work / 'spdlog'
        prefix.mkdir()
        (prefix / 'include').symlink_to(include, target_is_directory=True)
        (prefix / 'CMakeLists.txt').write_text('message(FATAL_ERROR "ran upstream spdlog")\n')
        self.configure('download-only', *options, local['JSON'], local['TOML'],
                       f'-DCPM_spdlog_SOURCE={prefix}')

    def test_retry_and_checksum(self):
        content = b'// verified header\n'
        requests = []

        class Handler(BaseHTTPRequestHandler):
            def do_GET(self):
                requests.append(self.path)
                if len(requests) < 3 or len(requests) > 4:
                    self.send_error(503)
                    return
                self.send_response(200)
                self.end_headers()
                self.wfile.write(content)

            def log_message(self, *_):
                pass

        server = HTTPServer(('127.0.0.1', 0), Handler)
        self.addCleanup(server.server_close)
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        self.addCleanup(thread.join)
        self.addCleanup(server.shutdown)
        (self.work / 'CMakeLists.txt').write_text(f'''cmake_minimum_required(VERSION 3.22)
project(offline NONE)
include("{ROOT}/cmake/base/header_dependency.cmake")
lightroot_header(example example::example EXAMPLE_INCLUDE_DIR example/header.hpp
    "http://127.0.0.1:{server.server_port}/header.hpp" "${{DIGEST}}")
''')
        options = ['-DLIGHTROOT_FETCH_DEPS=ON', f'-DDIGEST={hashlib.sha256(content).hexdigest()}']
        self.configure('retry', *options, source=self.work)
        cached = self.work / 'retry/_deps/example-include/example/header.hpp'
        self.assertEqual(cached.read_bytes(), content)
        self.configure('retry', *options, source=self.work)
        self.assertEqual(requests, ['/header.hpp'] * 3)
        log = self.configure('bad', '-DLIGHTROOT_FETCH_DEPS=ON', '-DDIGEST=' + '0' * 64,
                             source=self.work, success=False)
        self.assertIn('Checksum mismatch', log)
        self.assertFalse((self.work / 'bad/_deps/example-include/example/header.hpp').exists())
        cached.write_bytes(b'corrupt')
        log = self.configure('retry', '-DLIGHTROOT_FETCH_DEPS=OFF', source=self.work, success=False)
        self.assertIn('Checksum mismatch', log)
        self.assertIn('-DEXAMPLE_INCLUDE_DIR', log)
        self.assertEqual(len(requests), 4)
        log = self.configure('unavailable', *options, source=self.work, success=False)
        self.assertIn('-DEXAMPLE_INCLUDE_DIR', log)
        self.assertIn('example::example', log)
        self.assertEqual(len(requests), 7)
        self.assertFalse(list((self.work / 'unavailable').rglob('header.hpp*')))


if __name__ == '__main__':
    unittest.main(verbosity=2)

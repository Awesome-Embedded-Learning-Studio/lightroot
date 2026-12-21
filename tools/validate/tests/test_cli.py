"""Exercise the public validator entry point from an unrelated working directory."""

import subprocess
import sys
import unittest
from pathlib import Path
from tempfile import TemporaryDirectory

CLI = Path(__file__).resolve().parents[1]
DIST = """[distribution]
name = "debian"
backend = "apt"
suite = "trixie"
architecture = "amd64"
mirror = "https://mirror.invalid/debian"
[packages]
include = ["curl"]
probe = "curl"
"""
SOURCE = f"""[source]
bytes = 1
sha256 = "{"a" * 64}"
directory = "src"
"""
SDK = f"""{SOURCE}[toolchain]
architecture = "x86_64"
cross_prefix = "bin/x86_64-linux-"
sysroot = "sysroot"
"""
TARGET = '[target]\narchitecture = "x86_64"\n[native.toolchain]\nrecipe = "sdk.toml"\n'
ASSEMBLE = '[assemble]\noutput = "out"\n'
IMAGE = "[ext2]\nsize_mib = 32\ninodes = 1024\n"
HOOK = 'script = "hook.sh"\ninterpreter = ["sh"]\n'
OVERLAY = "[hooks.overlay]\n" + HOOK
POST = "[hooks.post_image]\n" + HOOK


class ValidatorTests(unittest.TestCase):
    def setUp(self) -> None:
        self.cwd = Path(self.enterContext(TemporaryDirectory()))
        self.marker = self.cwd / "executed"
        self.write("hook.sh", f'touch "{self.marker}"\n')

    def write(self, name: str, text: str) -> None:
        path = self.cwd / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")

    def cli(self, code: int, *args: str) -> str:
        result = subprocess.run(
            [sys.executable, str(CLI), *args],
            cwd=self.cwd,
            text=True,
            capture_output=True,
            timeout=10,
        )
        output = (result.stdout + result.stderr).lower()
        self.assertFalse(self.marker.exists(), "validator ran a hook or install command")
        self.assertNotIn("traceback", output)
        self.assertEqual(result.returncode, code, output)
        if code:
            self.assertIn("error", output)
        return output

    def invalid(self, text: str, field: str) -> None:
        self.write("profile.toml", text)
        output = self.cli(1, "profile.toml")
        self.assertIn("profile.toml", output)
        self.assertIn(field, output)

    def package(self, name: str, dependency: str = "") -> str:
        depends = f'depends = ["{dependency}"]\n' if dependency else ""
        self.write(
            f"{name}.toml",
            f'{SOURCE}[package]\nname = "{name}"\nversion = "1"\n{depends}'
            f'install = ["touch", "{self.marker}"]\n',
        )
        return f'[[native.packages]]\nrecipe = "{name}.toml"\n'

    def test_offline_distribution_and_directory_scan(self) -> None:
        self.write("profiles/debian/good.toml", DIST)
        self.write("profiles/ignore.txt", "[")
        self.cli(0, "--strict-order", "profiles")
        self.write("profiles/debian/broken.toml", "[distribution")
        self.assertIn("broken.toml", self.cli(1, "profiles"))
        self.assertIn("missing.toml", self.cli(1, "missing.toml"))

    def test_fields(self) -> None:
        for text, field in (
            (DIST + "[unknown_domain]\n", "unknown_domain"),
            (DIST + "unexpected_key = true\n", "unexpected_key"),
            (DIST.replace('probe = "curl"', 'probe = "wget"'), "probe"),
            (OVERLAY + ASSEMBLE + IMAGE.replace("32", "true"), "size_mib"),
            (OVERLAY + ASSEMBLE + POST, "post_image"),
        ):
            with self.subTest(field=field):
                self.invalid(text, field)

    def test_hook_order(self) -> None:
        self.write("task.toml", OVERLAY + ASSEMBLE + IMAGE + POST)
        self.cli(0, "--strict-order", "task.toml")
        for text in (ASSEMBLE + OVERLAY + IMAGE + POST, OVERLAY + ASSEMBLE + POST + IMAGE):
            with self.subTest(profile=text):
                self.write("task.toml", text)
                warning = self.cli(0, "task.toml")
                self.assertIn("warning", warning)
                self.assertIn("task.toml", warning)
                self.assertIn("task.toml", self.cli(1, "--strict-order", "task.toml"))

    def test_recipe_root_kind_and_architecture(self) -> None:
        self.write("profiles/task.toml", TARGET + ASSEMBLE)
        self.write("inputs/sdk.toml", SDK)
        self.cli(0, "--root", "inputs", "profiles/task.toml")
        self.assertIn("sdk.toml", self.cli(1, "profiles/task.toml"))
        self.package("sdk")
        self.assertIn("toolchain", self.cli(1, "profiles/task.toml"))
        self.write("sdk.toml", SDK.replace("x86_64", "aarch64"))
        self.assertIn("architecture", self.cli(1, "profiles/task.toml"))

    def test_sdk_and_base_archive_pipeline_order(self) -> None:
        self.write("sdk.toml", SDK)
        self.write("previous/rootfs.tar", "")
        self.write("layer/file", "")
        options = (
            '[native]\njobs=2\ncache="cache"\n'
            "package_cache=true\nexport_sdk=true\nsdk_archive=true\n"
        )
        inputs = 'export_directory=true\nbase_archive="previous/rootfs.tar"\nlayers=["layer"]\n'
        target = TARGET.replace("[native.toolchain]", options + "[native.toolchain]")
        pipeline = target + self.package("app") + OVERLAY + ASSEMBLE + inputs + IMAGE + POST
        self.write("task.toml", pipeline)
        self.cli(0, "--strict-order", "--check-files", "task.toml")
        for field, following in (
            ('cache="cache"', "package_cache=true"),
            ("package_cache=true", "export_sdk=true"),
            ("export_sdk=true", "sdk_archive=true"),
            ("export_directory=true", 'base_archive="previous/rootfs.tar"'),
            ('base_archive="previous/rootfs.tar"', 'layers=["layer"]'),
        ):
            with self.subTest(field=field):
                swapped = pipeline.replace(f"{field}\n{following}", f"{following}\n{field}")
                self.write("task.toml", swapped)
                self.assertIn("warning", self.cli(0, "task.toml"))
                error = self.cli(1, "--strict-order", "task.toml")
                self.assertIn("build order", error)
                self.assertIn(field.split("=")[0], error)

    def test_sdk_export_requirements(self) -> None:
        app = self.package("app") + ASSEMBLE
        self.invalid("[native]\nexport_sdk=true\n" + app, "native.export_sdk")
        self.invalid("[native]\nsdk_archive=true\n" + app, "native.sdk_archive")
        self.invalid("[native]\nexport_sdk=false\nsdk_archive=true\n" + app, "native.sdk_archive")
        for key in ("package_cache", "export_sdk", "sdk_archive"):
            with self.subTest(key=key):
                self.invalid(f"[native]\n{key}=1\n" + app, f"native.{key}")
        flags = "[native]\npackage_cache=true\nexport_sdk=false\nsdk_archive=false\n"
        self.write("task.toml", flags + app)
        self.cli(0, "--strict-order", "task.toml")

    def test_base_archive_only_resolves_under_root(self) -> None:
        self.write("task.toml", ASSEMBLE + 'base_archive="rootfs.tar"\n')
        self.write("rootfs.tar", "wrong location")
        (self.cwd / "inputs").mkdir()
        options = ("--root", "inputs", "--strict-order")
        self.cli(0, *options, "task.toml")
        error = self.cli(1, *options, "--check-files", "task.toml")
        self.assertIn("assemble.base_archive", error)
        self.assertIn("inputs/rootfs.tar", error)
        self.write("inputs/rootfs.tar", "")
        self.cli(0, *options, "--check-files", "task.toml")
        self.write("task.toml", ASSEMBLE + 'base_archive="."\n')
        self.assertIn("assemble.base_archive", self.cli(1, *options, "--check-files", "task.toml"))

    def test_package_dependencies(self) -> None:
        app = self.package("app", "libfoo")
        lib = self.package("libfoo")
        self.write("task.toml", app + lib + ASSEMBLE)
        self.assertIn("place libfoo before app", self.cli(0, "task.toml"))
        self.write("ordered.toml", lib + app + ASSEMBLE)
        self.cli(0, "--strict-order", "ordered.toml")
        self.write("missing.toml", app + ASSEMBLE)
        self.assertIn("libfoo", self.cli(1, "missing.toml"))
        self.package("libfoo", "app")
        self.assertRegex(self.cli(1, "task.toml"), "cycl|circular")

    def test_patches_resolve_next_to_recipe(self) -> None:
        self.write(
            "inputs/lib/pkg.toml",
            f'{SOURCE}[package]\nname="lib"\nversion="1"\nautotools=true\n'
            'patches=["fixes/1.patch"]\n',
        )
        self.write(
            "task.toml",
            '[[native.packages]]\nrecipe="lib/pkg.toml"\n' + ASSEMBLE + "export_directory=true\n",
        )
        self.write("inputs/fixes/1.patch", "wrong location")
        self.cli(0, "--root", "inputs", "task.toml")
        for path in ("task.toml", "inputs/lib/pkg.toml"):
            output = self.cli(1, "--root", "inputs", "--check-files", path)
            self.assertIn("package.patches[0]", output)
            self.assertIn("lib/fixes/1.patch", output)
        self.write("inputs/lib/fixes/1.patch", "right location")
        self.cli(0, "--root", "inputs", "--strict-order", "--check-files", "task.toml")

    def test_local_source_selection_and_inputs(self) -> None:
        self.write(
            "inputs/lib/pkg.toml",
            '[source]\nlocal="vendor/src"\n[package]\nname="lib"\nversion="1"\ncmake=true\n'
            'configure_args=["-DROOT={srcdir}", "-DOUT={builddir}"]\n'
            f'post_install=["touch", "{self.marker}"]\n',
        )
        selection = '[[native.packages]]\nrecipe="lib/pkg.toml"\n'
        self.write("task.toml", selection + ASSEMBLE)
        self.write("inputs/vendor/src/wrong.c", "")
        self.cli(0, "--root", "inputs", "task.toml")
        options = ("--root", "inputs", "--strict-order", "--check-files")
        self.assertIn("lib/vendor", self.cli(1, *options, "task.toml"))
        self.write("inputs/lib/vendor/src/main.c", "")
        self.cli(0, *options, "task.toml")
        for key in ("archive", "archive_dir"):
            with self.subTest(key=key):
                self.write("task.toml", selection + f'{key}="mirror"\n' + ASSEMBLE)
                self.assertIn(f"native.packages[0].{key}", self.cli(1, *options, "task.toml"))

    def test_local_source_rejects_files_and_symlinks(self) -> None:
        self.write("src/sub/main.c", "")
        (self.cwd / "link").symlink_to("src")
        (self.cwd / "src/sub/alias").symlink_to("main.c")
        for local in ("src/sub/main.c", "link", "link/sub", "src"):
            with self.subTest(local=local):
                self.write(
                    "pkg.toml",
                    f'[source]\nlocal="{local}"\n[package]\nname="lib"\nversion="1"\ncmake=true\n',
                )
                self.cli(0, "pkg.toml")
                self.assertIn("source.local", self.cli(1, "--check-files", "pkg.toml"))

    def test_host_dependency_direction(self) -> None:
        app = self.package("app", "generator")
        lib = self.package("support")
        generator = '[[native.packages]]\nrecipe="generator.toml"\n'
        host = f'{SOURCE}[package]\nname="generator"\nversion="1"\nhost=true\nautotools=true\n'
        self.write("generator.toml", host)
        self.write("task.toml", generator + app + ASSEMBLE)
        self.cli(0, "--strict-order", "task.toml")
        self.write("generator.toml", host + 'depends=["support"]\n')
        self.write("task.toml", generator + lib + ASSEMBLE)
        self.assertIn("cannot depend on target support", self.cli(1, "task.toml"))
        self.write("support.toml", host.replace("generator", "support"))
        self.write("task.toml", lib + generator + ASSEMBLE)
        self.cli(0, "--strict-order", "task.toml")


if __name__ == "__main__":
    unittest.main()

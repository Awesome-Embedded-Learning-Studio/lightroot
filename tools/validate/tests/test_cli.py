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


if __name__ == "__main__":
    unittest.main()

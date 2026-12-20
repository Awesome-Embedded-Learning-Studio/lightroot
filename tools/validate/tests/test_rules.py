"""Check rule consistency and edge cases without invoking LightRoot."""

import unittest
from pathlib import Path
from tempfile import TemporaryDirectory

from lightroot_validate.schema import CHOICES, ORDER, PATTERNS, RANGES, TABLES, Diagnostic
from lightroot_validate.validator import Validator

SOURCE = f"""[source]
url = 'https://example.invalid/app.tar.gz'
bytes = 42
sha256 = '{"a" * 64}'
directory = 'app'
"""
PACKAGE = """[package]
name = 'app'
version = '1'
configure = ['cp', '{config}', '.config']
build = ['make', '-j{jobs}', 'CC={cross}gcc']
install = ['make', 'DESTDIR={destdir}', 'install']
"""
BASE = "[assemble]\noutput = 'result'\nlayers = ['input']\n"


class Rules(unittest.TestCase):
    def setUp(self) -> None:
        self.root = Path(self.enterContext(TemporaryDirectory()))
        self.profile = self.root / "task.toml"

    def check(self, text: str, *, files: bool = False) -> list[Diagnostic]:
        self.profile.write_text(text, encoding="utf-8")
        result = Validator(self.root, check_files=files).check([self.profile])
        self.assertEqual(self.profile.read_text(encoding="utf-8"), text)
        self.assertFalse((self.root / "result").exists())
        return result

    def test_field_definitions_are_connected(self) -> None:
        scalars = {
            "text",
            "guest",
            "guest_map",
            "environment",
            "argument",
            "relative",
            "top_dir",
            "url",
            "bool",
            "block_size",
            *RANGES,
            *PATTERNS,
            *CHOICES,
        }
        used = set(ORDER)
        for fields in TABLES.values():
            for spec in fields.values():
                kind = spec.removesuffix("?").removesuffix("[]")
                self.assertIn(kind, scalars | TABLES.keys())
                used.add(kind)
        self.assertFalse(TABLES.keys() - used)
        for root, sections in ORDER.items():
            self.assertEqual(len(sections), len(set(sections)))
            self.assertEqual({key.split(".")[0] for key in sections}, TABLES[root].keys())

    def test_keys_and_order_have_locations(self) -> None:
        problems = self.check(BASE + "diretories = []\n")
        self.assertEqual(problems[0].line, 4)
        self.assertIn("did you mean 'directories'", str(problems[0]))
        warnings = self.check(PACKAGE + SOURCE)
        self.assertEqual(len(warnings), 1)
        self.assertTrue(warnings[0].warning)
        self.assertEqual(warnings[0].line, 7)
        self.assertEqual(self.check(SOURCE + PACKAGE), [])
        unordered = BASE + "required = ['/bin/sh']\ndevices = []\n"
        self.assertIn("before assemble.required", str(self.check(unordered)[0]))

    def test_recipe_constraints(self) -> None:
        for old, new in (
            ("'a" + "a" * 63 + "'", "'no-digest'"),
            ("bytes = 42", "bytes = false"),
            ("https:", "http:"),
            ("directory = 'app'", "directory = 'app/sub'"),
            ("{config}", "{unknown}"),
            ("['make', 'DESTDIR={destdir}', 'install']", "[]"),
        ):
            with self.subTest(replacement=new):
                issues = self.check((SOURCE + PACKAGE).replace(old, new))
                self.assertTrue(any(not item.warning for item in issues))

    def test_selected_recipe_arguments_and_duplicate_packages(self) -> None:
        (self.root / "app.toml").write_text(SOURCE + PACKAGE, encoding="utf-8")
        select = "[[native.packages]]\nrecipe = 'app.toml'\n"
        errors = self.check(select + select + BASE)
        for fragment in ("{config}", "{cross}", "duplicate package"):
            self.assertTrue(any(fragment in error.message for error in errors))
        self.assertTrue(any(error.line == 3 for error in errors))

    def test_device_ranges_and_permissions(self) -> None:
        tty = "path='/dev/tty', type='char', major=4, minor=0"
        for extra in (
            f"devices = [{{ {tty}, count=4 }}]",
            f"devices = [{{ {tty}, start=0, count=2, step=1048576 }}]",
            f"devices = [{{ {tty}, start=0, count=4 }}, {{ {tty}, start=3 }}]",
            "permissions = [{ path='/bin', mode=0o755, recursive=true }]",
            "permissions = [{ path='/bin' }]",
            "directories = ['/etc/../bin']",
            "programs = ['/bin/tool']",
            "[ext2]\nsize_mib = 32\ninodes = 1024\nblock_size = 512",
            "[hooks.overlay]\nscript='run'\ninputs={HOME='override'}",
        ):
            with self.subTest(extra=extra):
                self.assertTrue(any(not item.warning for item in self.check(BASE + extra)))

    def test_deferred_external_inputs(self) -> None:
        self.assertEqual(self.check(BASE), [])
        self.assertIn("layer directory", str(self.check(BASE, files=True)[0]))
        (self.root / "input").mkdir()
        self.assertEqual(self.check(BASE, files=True), [])

    def test_unreadable_input_and_non_toml_types(self) -> None:
        self.profile.write_bytes(b"\xff\xff")
        self.assertTrue(Validator(self.root).check([self.profile]))
        for text in ("", "[", "[assemble]\noutput=2020-01-01", "assemble = false"):
            self.assertTrue(any(not item.warning for item in self.check(text)))

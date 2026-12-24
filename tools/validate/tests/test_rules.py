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
APP = "[package]\nname = 'app'\nversion = '1'\n"
SDK = """[toolchain]
architecture = 'arm'
cross_prefix = 'bin/arm-linux-'
sysroot = 'sysroot'
cflags = ['-mcpu=cortex-a7', '-mfloat-abi=hard']
[runtime]
strip = true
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
            "commands",
            "relative",
            "top_dir",
            "filename",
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

    def test_single_file_sources_and_sdk_settings(self) -> None:
        single = SOURCE.replace("directory = 'app'", "filename = 'firmware.bin'")
        self.assertEqual(self.check(single + PACKAGE), [])
        self.assertEqual(self.check(SOURCE + SDK), [])
        for text, key in (
            (single + SDK, "source.filename"),
            (SOURCE + "filename = 'app'\n" + PACKAGE, "source"),
            (SOURCE.split("directory")[0] + PACKAGE, "source"),
            (SOURCE + SDK.replace("'-mfloat-abi=hard'", "4"), "toolchain.cflags[1]"),
            (SOURCE + SDK.replace("strip = true", "strip = 1"), "runtime.strip"),
            (BASE.replace("layers", "export_directory = 1\nlayers"), "assemble.export_directory"),
        ):
            with self.subTest(key=key):
                self.assertEqual([i.key for i in self.check(text) if not i.warning], [key])
        for name in ("", ".", "..", "/etc/file", "nested/file", "../file", "file/"):
            with self.subTest(name=name):
                problems = self.check(single.replace("firmware.bin", name) + PACKAGE)
                self.assertEqual(problems[0].key, "source.filename")

    def test_local_and_download_source_constraints(self) -> None:
        local = "[source]\nlocal = 'vendor/app'\n"
        self.assertEqual(self.check(local + PACKAGE), [])
        self.assertEqual(self.check(local + SDK)[0].key, "source.local")
        for name in ("", ".", "..", "/src", "a/../b", "src/"):
            with self.subTest(name=name):
                issues = self.check(local.replace("vendor/app", name) + PACKAGE)
                self.assertEqual(issues[0].key, "source.local")
        for field in [*SOURCE.splitlines()[1:], "filename = 'file'"]:
            with self.subTest(field=field):
                text = f"[source]\n{field}\nlocal = 'src'\n" + PACKAGE
                self.assertEqual(self.check(text)[0].key, "source.local")
        for recipe in (SDK, PACKAGE):
            issues = self.check("[source]\ndirectory = 'app'\n" + recipe)
            self.assertEqual([i.key for i in issues], ["source.bytes", "source.sha256"])

    def test_cmake_commands_and_directory_placeholders(self) -> None:
        recipe = SOURCE + APP + "cmake = true\n"
        self.assertEqual(self.check(recipe), [])
        staged = SOURCE + APP + "staging = true\ncmake = true\n"
        self.assertEqual(self.check(staged + "runtime_files = ['usr/lib/*.so.*']"), [])
        for invalid in (
            recipe + "runtime_files=['bin/*']",
            staged + "runtime_files=[]",
            staged + "runtime_files=['../path']",
        ):
            self.assertIn("package.runtime_files", self.check(invalid)[0].key)
        commands = (
            "configure_args = ['-DROOT={srcdir}']\n"
            "build = ['cmake', '--build', '{builddir}']\n"
            "install = [['cmake', '--install', '{builddir}']]\n"
        )
        self.assertEqual(self.check(recipe + commands), [])
        self.assertEqual(self.check(SOURCE + APP + "autotools=false\ncmake=true"), [])
        for fields, key in (
            ("cmake=1", "cmake"),
            ("cmake=false", "install"),
            ("autotools=true\ncmake=true", "cmake"),
            ("cmake=true\nconfigure=['cmake']", "configure"),
            ("cmake=true\nconfigure_args=['{buidldir}']", "configure_args[0]"),
        ):
            with self.subTest(fields=fields):
                issues = self.check(SOURCE + APP + fields)
                self.assertEqual([i.key for i in issues], [f"package.{key}"])

    def test_command_shapes(self) -> None:
        for step in ("prepare", "configure", "build", "install", "post_install"):
            fields = {step: "COMMAND"}
            fields.setdefault("install", "['copy']")
            recipe = (
                SOURCE
                + APP
                + "".join(f"{key} = {fields[key]}\n" for key in TABLES["package"] if key in fields)
            )
            for command in ("['run']", "[['run'], ['run', '{host}', '{staging}']]"):
                with self.subTest(step=step, command=command):
                    self.assertEqual(self.check(recipe.replace("COMMAND", command)), [])
            for command in ("'run'", "[]", "[[]]", "['a', ['b']]", "[['a'], 2]", "[[['a']]]"):
                with self.subTest(step=step, command=command):
                    result = self.check(recipe.replace("COMMAND", command))
                    self.assertTrue(
                        any(i.key.startswith(f"package.{step}") and not i.warning for i in result)
                    )

    def test_package_options(self) -> None:
        valid = (
            SOURCE + APP + "staging=true\nautotools=true\nstrip=true\n"
            "preserve_existing=true\nprepare=['autoreconf']\nconfigure_args=['--prefix=/usr']\n"
        )
        self.assertEqual(self.check(valid), [])
        for fields, key in (
            ("", "install"),
            ("configure_args=[]\ninstall=['cp']", "configure_args"),
            ("autotools=true\nconfigure=['./configure']", "configure"),
            ("autotools=true\nconfigure_args=[['run']]", "configure_args[0]"),
            ("host=true\nstaging=true\nautotools=true", "staging"),
            ("host=true\nautotools=true\nstrip=true", "strip"),
            ("install=[['run'],['{missing}']]", "install[1][0]"),
            ("patches=['../fix.patch']\ninstall=['cp']", "patches[0]"),
            ("patches=['/fix.patch']\ninstall=['cp']", "patches[0]"),
        ):
            with self.subTest(fields=fields):
                issues = self.check(SOURCE + APP + fields)
                self.assertEqual([i.key for i in issues if not i.warning], [f"package.{key}"])
        for slot in ("triplet", "cross", "sysroot"):
            with self.subTest(slot=slot):
                recipe = SOURCE + APP + f"host=true\ninstall=[['cp', '{{{slot}}}']]"
                self.assertIn(f"{{{slot}}}", self.check(recipe)[0].message)

    def test_argument_availability_in_all_commands(self) -> None:
        recipe = (
            SOURCE + APP + "autotools = true\n"
            "prepare = [['cp', '{config}']]\n"
            "configure_args = ['--host={triplet}']\n"
            "post_install = [['echo', '{host}'], ['{cross}strip', '{sysroot}', '{staging}']]\n"
        )
        (self.root / "app.toml").write_text(recipe, encoding="utf-8")
        select = "[[native.packages]]\nrecipe = 'app.toml'\n"
        issues = self.check(select + BASE)
        self.assertEqual(len(issues), 4)
        for slot in ("config", "triplet", "cross", "sysroot"):
            self.assertTrue(any(f"{{{slot}}}" in issue.message for issue in issues))
        (self.root / "sdk.toml").write_text(SOURCE + SDK, encoding="utf-8")
        target = "[target]\narchitecture='arm'\n[native.toolchain]\nrecipe='sdk.toml'\n"
        self.assertEqual(self.check(target + select + "config='app.conf'\n" + BASE), [])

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

    def test_base_archive_excludes_output_tree(self) -> None:
        profile = "[assemble]\noutput = 'result'\nbase_archive = "
        (self.root / "alias").symlink_to("result", target_is_directory=True)
        for value in (
            "false",
            "''",
            "'result'",
            "'result/rootfs.tar'",
            "'alias/rootfs.tar'",
            "'temp/../result/rootfs.tar'",
            repr(str(self.root / "result/base.tar")),
        ):
            with self.subTest(value=value):
                issues = self.check(profile + value)
                self.assertEqual([issue.key for issue in issues], ["assemble.base_archive"])
        self.assertEqual(self.check(profile + "'result-old/rootfs.tar'"), [])

    def test_unreadable_input_and_non_toml_types(self) -> None:
        self.profile.write_bytes(b"\xff\xff")
        self.assertTrue(Validator(self.root).check([self.profile]))
        for text in ("", "[", "[assemble]\noutput=2020-01-01", "assemble = false"):
            self.assertTrue(any(not item.warning for item in self.check(text)))

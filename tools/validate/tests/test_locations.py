import tomllib
import unittest

from lightroot_validate.locations import locations


class LocationsTest(unittest.TestCase):
    def test_interleaved_hooks_keep_source_order(self) -> None:
        source = """# [ignored]
[hooks.overlay]
script = 'overlay.py'
[assemble]
output = 'out'
[ext2] # [ignored]
[hooks.post_image]
script = 'sector.py'"""
        tomllib.loads(source)
        self.assertEqual(
            list(locations(source).items()),
            [
                ("hooks.overlay", 2),
                ("hooks.overlay.script", 3),
                ("assemble", 4),
                ("assemble.output", 5),
                ("ext2", 6),
                ("hooks.post_image", 7),
                ("hooks.post_image.script", 8),
            ],
        )

    def test_multiline_values_and_comments_do_not_create_declarations(self) -> None:
        source = (
            'message = """escaped \\"""\n[hooks.fake]\nkey = 1\n""""\n'
            "literal = '''\n[[fake]]\n'''\n"
            "entries = [ # ]\n"
            "  [1],\n"
            "  { name = ']', x = [1, 2] },\n"
            "]\n"
            'inputs = { script = "# [ignored]" }\n'
            "[assemble]\n"
        )
        tomllib.loads(source)
        self.assertEqual(
            locations(source),
            {"message": 1, "literal": 5, "entries": 8, "inputs": 12, "assemble": 13},
        )

    def test_quoted_names_and_dotted_keys(self) -> None:
        source = (
            '  [ "hooks" . "over\\u006cay" ]\r\n'
            "  'inputs' . 'a=b#]' = 'value'\r\n"
            '  "script" = "overlay.py"\r\n'
        )
        tomllib.loads(source)
        self.assertEqual(
            locations(source),
            {"hooks.overlay": 1, "hooks.overlay.inputs.a=b#]": 2, "hooks.overlay.script": 3},
        )

    def test_array_elements_and_their_subtables(self) -> None:
        source = """[[native.packages]]
recipe = 'one'
[native.packages.options]
enabled = true
[[native.packages]]
recipe = 'two'
[native.packages.options]
enabled = false
"""
        tomllib.loads(source)
        self.assertEqual(
            locations(source),
            {
                "native.packages": 1,
                "native.packages[0]": 1,
                "native.packages[0].recipe": 2,
                "native.packages[0].options": 3,
                "native.packages[0].options.enabled": 4,
                "native.packages[1]": 5,
                "native.packages[1].recipe": 6,
                "native.packages[1].options": 7,
                "native.packages[1].options.enabled": 8,
            },
        )

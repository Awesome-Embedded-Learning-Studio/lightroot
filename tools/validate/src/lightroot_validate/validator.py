"""Load each input once, resolve recipes relative to the build root and check dependencies."""

from __future__ import annotations

import tomllib
from graphlib import CycleError, TopologicalSorter
from pathlib import Path
from urllib.parse import urlsplit

from .checks import check_values
from .locations import locations
from .schema import TABLES, Diagnostic, Document, Table, check_shape


def _kind(data: Table) -> str:
    if TABLES["assembly_profile"].keys() & data.keys():
        return "assembly_profile"
    if TABLES["apt_profile"].keys() & data.keys():
        return "apt_profile"
    if "toolchain" in data or "runtime" in data:
        return "sdk_recipe"
    return "package_recipe"


class Validator:
    """A read-only validation session with a shared cache for referenced recipes."""

    def __init__(self, root: Path, *, check_files: bool = False) -> None:
        self.root = root.absolute()
        self.check_files = check_files
        self.documents: dict[Path, Document] = {}

    def _load(self, path: Path) -> Document:
        path = path.absolute()
        if path in self.documents:
            return self.documents[path]
        doc = Document(path, "", {}, {})
        self.documents[path] = doc
        try:
            if not path.is_file():
                raise ValueError("expected an existing regular TOML file")
            source = path.read_text(encoding="utf-8")
            doc.data = tomllib.loads(source)
            doc.lines = locations(source)
            doc.kind = _kind(doc.data)
            check_shape(doc)
            if doc.valid:
                check_values(doc, self.root)
        except (OSError, ValueError, RuntimeError) as error:
            doc.report("", str(error))
        return doc

    def _file(self, doc: Document, key: str, value: str) -> None:
        path = self.root / value
        if not path.is_file():
            doc.report(key, f"missing file: {path}")

    def _recipe(self, doc: Document, key: str, selection: Table, kind: str) -> Document | None:
        if "archive" in selection and "archive_dir" in selection:
            doc.report(key, "archive and archive_dir are mutually exclusive")
        if self.check_files and "config" in selection:
            self._file(doc, f"{key}.config", selection["config"])
        recipe = self._load(self.root / selection["recipe"])
        if not recipe.valid or recipe.kind != kind:
            expected = "toolchain" if kind == "sdk_recipe" else "package"
            doc.report(f"{key}.recipe", f"expected a valid {expected} recipe: {recipe.path}")
            return None
        if "archive_dir" in selection:
            url = recipe.data["source"].get("url", "")
            if urlsplit(url).path.split("/")[-1] in ("", ".", ".."):
                doc.report(f"{key}.archive_dir", "source.url must include an archive filename")
        return recipe

    def _native(self, doc: Document) -> None:
        native = doc.data["native"]
        if "toolchain" in native:
            sdk = self._recipe(doc, "native.toolchain", native["toolchain"], "sdk_recipe")
            arch = doc.data.get("target", {}).get("architecture")
            if sdk and arch != sdk.data["toolchain"]["architecture"]:
                doc.report("native.toolchain.recipe", "toolchain must match target.architecture")

        packages: dict[str, list[str]] = {}
        keys: dict[str, str] = {}
        for index, selection in enumerate(native.get("packages", [])):
            key = f"native.packages[{index}]"
            recipe = self._recipe(doc, key, selection, "package_recipe")
            if recipe is None:
                continue
            package = recipe.data["package"]
            name = package["name"]
            if name in packages:
                doc.report(key, f"duplicate package: {name}")
                continue
            keys[name] = key
            packages[name] = package.get("depends", [])
            args = [
                arg for step in ("configure", "build", "install") for arg in package.get(step, [])
            ]
            for slot in ("config", "cross", "sysroot"):
                available = "config" in selection if slot == "config" else "toolchain" in native
                if not available and any(f"{{{slot}}}" in arg for arg in args):
                    doc.report(key, f"{name} requires a value for {{{slot}}}")
        for name, dependencies in packages.items():
            for dependency in dependencies:
                if dependency not in packages:
                    doc.report(keys[name], f"{name} requires missing package {dependency}")
        try:
            TopologicalSorter(packages).prepare()
        except CycleError as error:
            doc.report("native.packages", "dependency cycle: " + " -> ".join(error.args[1]))
            return
        # A dependency declared later is valid: the builder sorts it before its consumers.
        seen: set[str] = set()
        for name, dependencies in packages.items():
            for dependency in dependencies:
                if dependency in packages and dependency not in seen:
                    doc.report(
                        keys[dependency],
                        f"build order: place {dependency} before {name}",
                        warning=True,
                    )
            seen.add(name)

    def check(self, paths: list[Path]) -> list[Diagnostic]:
        for path in paths:
            doc = self._load(path)
            if not doc.valid:
                continue
            try:
                if "native" in doc.data:
                    self._native(doc)
                if self.check_files:
                    for name, hook in doc.data.get("hooks", {}).items():
                        self._file(doc, f"hooks.{name}.script", hook["script"])
                    spec = doc.data.get("assemble", {})
                    for dest, src in spec.get("files", {}).items():
                        self._file(doc, f"assemble.files.{dest}", src)
                    for layer in spec.get("layers", []):
                        if not (self.root / layer).is_dir() or (self.root / layer).is_symlink():
                            doc.report("assemble.layers", f"expected a layer directory: {layer}")
                    if "verify" in doc.data:
                        self._file(doc, "verify.archive", doc.data["verify"]["archive"])
            except OSError as error:
                doc.report("", str(error))
        return [issue for doc in self.documents.values() for issue in doc.issues]

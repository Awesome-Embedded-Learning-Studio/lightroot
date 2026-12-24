"""Validate TOML shapes first so semantic checks only see well-typed input."""

from __future__ import annotations

import re
import tomllib
from dataclasses import dataclass, field
from difflib import get_close_matches
from importlib.resources import files
from pathlib import Path, PurePosixPath
from typing import Any
from urllib.parse import urlsplit

Table = dict[str, Any]
with files(__package__).joinpath("fields.toml").open("rb") as stream:
    _schema = tomllib.load(stream)
TABLES: dict[str, dict[str, str]] = _schema["tables"]
ORDER: dict[str, list[str]] = _schema["order"]

UINT_MAX = 2**32 - 2  # The C++ parser reserves UINT32_MAX.
RANGES = {
    "uint": (0, UINT_MAX),
    "positive": (1, UINT_MAX),
    "size": (1, 2**63 - 1),
    "mode": (0, 0o7777),
    "device_mode": (0, 0o777),
    "major": (0, 4095),
    "minor": (0, 0xFFFFF),
    "start": (0, 1_000_000),
    "count": (1, 4096),
}
CHOICES = {"architecture": ("x86_64", "aarch64", "arm"), "device_type": ("char", "block")}
PATTERNS = {
    "deb_name": r"[a-z0-9][a-z0-9+.\-]*[a-z0-9.]",
    "package_name": r"(?!\.)[a-zA-Z0-9_.+\-]+",
    "sha256": r"[0-9a-f]{64}",
}
TOOLCHAIN_SLOTS = {"cross", "sysroot", "triplet"}
SLOTS = TOOLCHAIN_SLOTS | {
    "config",
    "destdir",
    "jobs",
    "recipe",
    "host",
    "staging",
    "srcdir",
    "builddir",
}
RESERVED = {"HOME", "TMPDIR", "LC_ALL", "PATH", "LIGHTROOT_ARCH"}


@dataclass(frozen=True, slots=True)
class Diagnostic:
    path: Path
    line: int | None
    key: str
    message: str
    warning: bool = False

    def __str__(self) -> str:
        location = f"{self.path}:{self.line}" if self.line else str(self.path)
        level = "warning" if self.warning else "error"
        label = f"{self.key}: " if self.key else ""
        return f"{location}: {level}: {label}{self.message}"


@dataclass(slots=True)
class Document:
    path: Path
    kind: str
    data: Table
    lines: dict[str, int]
    issues: list[Diagnostic] = field(default_factory=list)
    # Record the first use so both standalone and selected recipes can check availability.
    placeholders: dict[str, str] = field(default_factory=dict)

    def report(self, key: str, message: str, *, warning: bool = False) -> None:
        parent = key
        while parent and parent not in self.lines:
            end = max(parent.rfind("."), parent.rfind("["))
            parent = parent[:end] if end >= 0 else ""
        self.issues.append(Diagnostic(self.path, self.lines.get(parent), key, message, warning))

    @property
    def valid(self) -> bool:
        return not any(not issue.warning for issue in self.issues)


def _scalar(kind: str, value: object) -> str | None:
    if kind == "bool":
        return None if isinstance(value, bool) else "expected a boolean"
    if kind == "block_size":
        if type(value) is not int or value not in (0, 1024, 2048, 4096):
            return "expected 0 (automatic), 1024, 2048 or 4096 bytes"
        return None
    if kind in RANGES:
        low, high = RANGES[kind]
        if type(value) is not int or not low <= value <= high:
            return f"expected an integer in {low}..{high}"
        return None
    if not isinstance(value, str) or not value.strip() or "\0" in value:
        return "expected a non-empty string without NUL"
    if kind in CHOICES and value not in CHOICES[kind]:
        return "expected " + ", ".join(CHOICES[kind])
    if kind in PATTERNS and not re.fullmatch(PATTERNS[kind], value):
        return f"invalid {kind}, expected {PATTERNS[kind]}"
    if kind == "url":
        try:
            if not value.startswith("https://") or not urlsplit(value).hostname:
                return "expected an HTTPS URL"
        except ValueError:
            return "invalid source URL"
    if kind in ("guest", "relative", "top_dir", "filename"):
        path = PurePosixPath(value)
        if str(path) != value or ".." in path.parts or value.startswith("//"):
            return "use a normalized path without '.' or '..' components"
        if kind == "guest":
            if not path.is_absolute() or len(value.encode()) > 4096:
                return "expected an absolute guest path of at most 4096 bytes"
        elif path.is_absolute() or not path.parts:
            return "expected a relative path"
        elif kind == "top_dir" and len(path.parts) != 1:
            return "expected a top-level directory name"
        elif kind == "filename" and len(path.parts) != 1:
            return "expected a single filename"
    return None


def _check_value(doc: Document, key: str, kind: str, value: object) -> None:
    if kind == "commands":
        if not isinstance(value, list) or not value:
            doc.report(key, "expected a non-empty command or list of commands")
        elif isinstance(value[0], list):
            for index, command in enumerate(value):
                if not isinstance(command, list) or not command:
                    doc.report(f"{key}[{index}]", "expected a non-empty command")
                else:
                    _check_value(doc, f"{key}[{index}]", "argument[]", command)
        else:
            _check_value(doc, key, "argument[]", value)
    elif kind.endswith("[]"):
        if not isinstance(value, list):
            doc.report(key, "expected an array")
            return
        for index, item in enumerate(value):
            _check_value(doc, f"{key}[{index}]", kind[:-2], item)
    elif kind in TABLES or kind in ("environment", "guest_map"):
        if not isinstance(value, dict):
            doc.report(key, "expected a table")
        elif kind in TABLES:
            _check_table(doc, key, kind, value)
        else:
            for name, item in value.items():
                item_key = f"{key}.{name}"
                if kind == "environment":
                    if not re.fullmatch(r"[A-Z0-9_]+", name) or name in RESERVED:
                        doc.report(item_key, "invalid or reserved hook input name")
                else:
                    _check_value(doc, item_key, "guest", name)
                _check_value(doc, item_key, "text", item)
    elif error := _scalar(kind, value):
        doc.report(key, error)
    elif kind == "argument" and isinstance(value, str):
        for slot in value.split("{")[1:]:
            name, end, _ = slot.partition("}")
            if not end or name not in SLOTS:
                doc.report(key, f"unknown or incomplete placeholder {{{name}}}")
            else:
                doc.placeholders.setdefault(name, key)


def _check_table(doc: Document, key: str, kind: str, values: Table) -> None:
    fields = TABLES[kind]
    prefix = f"{key}." if key else ""
    for name, spec in fields.items():
        if name in values:
            _check_value(doc, prefix + name, spec.removesuffix("?"), values[name])
        elif not spec.endswith("?"):
            doc.report(prefix + name, "missing required field")
    for name in sorted(values.keys() - fields.keys()):
        match = get_close_matches(name, fields, n=1)
        hint = f", did you mean '{match[0]}'?" if match else ""
        doc.report(prefix + name, "unknown key or section" + hint)

    # Section headers have a separate timeline: e.g. the two hooks surround assembly.
    if kind not in ORDER and kind != "hooks":
        keys = [name for name in values if name in fields]
        _suggest_order(doc, keys, list(fields), prefix)


def _suggest_order(doc: Document, actual: list[str], expected: list[str], prefix: str) -> None:
    previous = -1
    for key in actual:
        rank = expected.index(key)
        if rank < previous:
            doc.report(
                prefix + key,
                f"build order: place {prefix}{key} before {prefix}{expected[previous]}",
                warning=True,
            )
        else:
            previous = rank


def check_shape(doc: Document) -> None:
    _check_table(doc, "", doc.kind, doc.data)
    expected = ORDER[doc.kind]
    actual: list[str] = []
    for path in doc.lines:
        # A dotted assignment may introduce a whole section without a [header].
        if re.search(r"\[\d+\]", path):
            continue
        for section in reversed(expected):
            if path == section or path.startswith(section + "."):
                if section not in actual:
                    actual.append(section)
                break
    _suggest_order(doc, actual, expected, "")

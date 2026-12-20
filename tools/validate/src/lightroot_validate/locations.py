"""Best-effort declaration locations for TOML already validated by tomllib."""

import re
import tomllib
from collections.abc import Iterator

# Consume whole strings and comments so their punctuation cannot start a declaration.
_TOKEN = re.compile(
    r'"""(?:\\.|[^"\\]|"(?!""))*+"{3,5}'
    r"|'''.*?'{3,5}"
    r'|"(?:\\.|[^"\\])*"'
    r"|'[^']*'"
    r"|#[^\n]*|[\[\]{}=\n]",
    re.DOTALL,
)


def _declarations(source: str) -> Iterator[tuple[int, int, str]]:
    """Yield line, header bracket count (zero for assignments), and raw key."""
    line = 1
    start = depth = 0
    in_value = False
    for match in _TOKEN.finditer(source):
        token = match[0]
        if token == "\n" and not depth:
            start = match.end()
            in_value = False
        elif token == "=" and not depth:
            yield line, 0, source[start : match.start()]
            in_value = True
        elif token in ("[", "{"):
            depth += 1
        elif token in ("]", "}"):
            depth -= 1
            if not depth and not in_value:
                header = source[start : match.end()].strip()
                width = 2 if header.startswith("[[") else 1
                yield line, width, header[width:-width]
        line += token.count("\n")


def _parts(key: str) -> list[str]:
    # Let tomllib split dotted keys and unescape quoted names, without parsing values.
    node: object = tomllib.loads(f"{key} = 0")
    parts: list[str] = []
    while isinstance(node, dict):
        name, node = node.popitem()
        parts.append(name)
    return parts


def locations(source: str) -> dict[str, int]:
    """Map paths to their first 1-based line, preserving source declaration order."""
    result: dict[str, int] = {}
    latest: dict[str, int] = {}
    table: list[str] = []
    for line, width, key in _declarations(source):
        try:
            parts = _parts(key)
        except tomllib.TOMLDecodeError:
            # If the scanner lost the table boundary, only trust earlier locations.
            break
        if not width:
            result.setdefault(".".join(table + parts), line)
            continue

        # A subtable belongs to the most recent element of each enclosing array.
        table = parts
        for end in range(1, len(table)):
            index = latest.get(".".join(table[:end]))
            if index is not None:
                table[end - 1] += f"[{index}]"
        path = ".".join(table)
        result.setdefault(path, line)
        if width == 2:
            latest[path] = latest.get(path, -1) + 1
            table[-1] += f"[{latest[path]}]"
            result.setdefault(".".join(table), line)
    return result

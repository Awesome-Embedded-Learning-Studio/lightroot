"""Cross-field checks. These never run build commands or access the network."""

from __future__ import annotations

import re
from pathlib import Path

from .schema import TOOLCHAIN_SLOTS, Document, Table


def _overlap(doc: Document, root: Path, output: Path, cache: str | None, key: str) -> None:
    directory = root / cache if cache else output.parent / ".lightroot-cache"
    if directory.resolve().is_relative_to(output.resolve()):
        doc.report(key, "cache must be outside the output directory")


def _distribution(doc: Document, root: Path) -> None:
    dist = doc.data["distribution"]
    name, suite = dist["name"], dist["suite"]
    if (name, suite) not in {("debian", "trixie"), ("ubuntu", "noble")}:
        doc.report("distribution.suite", "expected debian/trixie or ubuntu/noble")
    if dist["architecture"] != "amd64":
        doc.report("distribution.architecture", "APT supports amd64 only")
    if dist["backend"] != "apt":
        doc.report("distribution.backend", "expected apt")
    mirror = r"https://[A-Za-z0-9.-]+(?::[0-9]+)?(?:/[A-Za-z0-9._~-]+)*/?"
    if not re.fullmatch(mirror, dist["mirror"]):
        doc.report("distribution.mirror", "expected a single HTTPS mirror URL")
    packages = doc.data["packages"]
    probe = packages.get("probe")
    keyring = {"debian": "debian-archive-keyring", "ubuntu": "ubuntu-keyring"}.get(name)
    if probe and (probe not in packages["include"] or probe == keyring):
        doc.report("packages.probe", "expected a package selected in packages.include")
    if "verify" in doc.data:
        if "build" in doc.data:
            doc.report("verify", "[build] and [verify] are mutually exclusive")
        return
    build = doc.data.get("build", {})
    output = root / build.get("output", f"out/{name}-{suite}-amd64")
    _overlap(doc, root, output, build.get("cache"), "build.cache")


def _devices(doc: Document, spec: Table) -> None:
    paths = {"/"} | (
        set(spec.get("files", {})) | set(spec.get("links", {})) | set(spec.get("directories", []))
    )
    for index, device in enumerate(spec.get("devices", [])):
        key = f"assemble.devices[{index}]"
        count, step = device.get("count", 1), device.get("step", 1)
        if count > 1 and "start" not in device:
            doc.report(key, "count > 1 requires start")
            continue
        if device["minor"] + (count - 1) * step > 0xFFFFF:
            doc.report(key, "device range exceeds the maximum minor number")
        for offset in range(count):
            name = device["path"]
            if "start" in device:
                name += str(device["start"] + offset)
            if name in paths:
                doc.report(key, f"device path already declared: {name}")
                break
            paths.add(name)


def _assembly(doc: Document, root: Path) -> None:
    spec = doc.data["assemble"]
    hooks = doc.data.get("hooks", {})
    native = doc.data.get("native", {})
    output = root / spec["output"]
    if "base_archive" in spec:
        if (root / spec["base_archive"]).resolve().is_relative_to(output.resolve()):
            doc.report("assemble.base_archive", "base archive must be outside the output directory")
    elif not (spec.get("layers") or spec.get("files") or native or "overlay" in hooks):
        doc.report("assemble", "expected base_archive, layers, files, a native build or an overlay")
    if (spec.get("programs") or spec.get("static_programs")) and "target" not in doc.data:
        doc.report("target.architecture", "required for ELF program checks")
    if "native" in doc.data:
        if not native.get("packages") and not native.get("toolchain"):
            doc.report("native", "expected packages or a toolchain")
        if native.get("export_sdk") and "toolchain" not in native:
            doc.report("native.export_sdk", "requires [native.toolchain]")
        if native.get("sdk_archive") and not native.get("export_sdk"):
            doc.report("native.sdk_archive", "requires native.export_sdk=true")
        _overlap(doc, root, output, native.get("cache"), "native.cache")
    for layer in spec.get("layers", []):
        directory = (root / layer).resolve()
        if output.resolve().is_relative_to(directory):
            doc.report("assemble.output", f"output is inside source layer {layer}")
        cache = root / native.get("cache", output.parent / ".lightroot-cache")
        if native and cache.resolve().is_relative_to(directory):
            doc.report("native.cache", f"cache is inside source layer {layer}")
    leaves: set[str] = set()
    for kind in ("files", "links"):
        for path in spec.get(kind, {}):
            if path == "/" or path in leaves or path in spec.get("directories", []):
                doc.report(f"assemble.{kind}", f"path already declared: {path}")
            leaves.add(path)
    _devices(doc, spec)
    for index, rule in enumerate(spec.get("permissions", [])):
        key = f"assemble.permissions[{index}]"
        if not {"uid", "gid", "mode"}.intersection(rule):
            doc.report(key, "expected uid, gid or mode")
        if rule.get("recursive") and "mode" in rule:
            doc.report(key, "mode cannot be recursive")
        if "mode" in rule and rule["path"] in spec.get("links", {}):
            doc.report(key, "cannot set mode on a symlink")
    if "post_image" in hooks and "ext2" not in doc.data:
        doc.report("hooks.post_image", "requires [ext2]")
    if image := doc.data.get("ext2"):
        blocks = image["size_mib"] * 1024**2 // (image.get("block_size") or 1024)
        if blocks >= 2**32:
            doc.report("ext2.size_mib", "image exceeds the 32-bit block count")


def _source(doc: Document) -> None:
    source = doc.data["source"]
    if "local" in source:
        if doc.kind != "package_recipe":
            doc.report("source.local", "only package recipes support local sources")
        if len(source) != 1:
            doc.report("source.local", "cannot be combined with other source fields")
        return
    for name in ("bytes", "sha256"):
        if name not in source:
            doc.report(f"source.{name}", "missing required field for a non-local source")
    if ("directory" in source) == ("filename" in source):
        doc.report("source", "specify exactly one of directory and filename")
    if doc.kind != "package_recipe" and "filename" in source:
        doc.report("source.filename", "only package recipes support single-file sources")


def _package(doc: Document) -> None:
    package = doc.data["package"]
    if "runtime_files" in package and (not package["runtime_files"] or not package.get("staging")):
        doc.report("package.runtime_files", "expected staging=true and a nonempty selection")
    if package["name"] in package.get("depends", []):
        doc.report("package.depends", "dependency cycle: package depends on itself")
    if package.get("autotools") and package.get("cmake"):
        doc.report("package.cmake", "autotools and cmake are mutually exclusive")
    if package.get("autotools") or package.get("cmake"):
        if "configure" in package:
            doc.report("package.configure", "use configure_args instead with Autotools or CMake")
    else:
        if "configure_args" in package:
            doc.report("package.configure_args", "requires autotools=true or cmake=true")
        if "install" not in package:
            doc.report("package.install", "missing required field for a custom build")
    if package.get("host"):
        for name in ("staging", "strip"):
            if package.get(name):
                doc.report(f"package.{name}", "cannot be enabled for a host package")
        for slot, key in doc.placeholders.items():
            if slot in TOOLCHAIN_SLOTS:
                doc.report(key, f"host packages cannot use {{{slot}}}")


def check_values(doc: Document, root: Path) -> None:
    if doc.kind == "apt_profile":
        _distribution(doc, root)
    elif doc.kind == "assembly_profile":
        _assembly(doc, root)
    else:
        _source(doc)
        if doc.kind == "package_recipe":
            _package(doc)

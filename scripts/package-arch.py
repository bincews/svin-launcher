#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Create a self-contained Arch build bundle from a Svin checkout."""

import argparse
import hashlib
import io
from pathlib import Path
import subprocess
import tarfile


ROOT = Path(__file__).resolve().parents[1]


def git(directory, *args):
    return subprocess.check_output(["git", "-C", str(directory), *args])


def add_bytes(archive, name, data, mode=0o644):
    entry = tarfile.TarInfo(name)
    entry.size = len(data)
    entry.mode = mode
    archive.addfile(entry, io.BytesIO(data))


def add_sources(archive, directory, prefix, paths):
    # Git preserves LF line endings, executable modes and the test symlinks on Windows.
    changed = set(git(directory, "diff", "HEAD", "--name-only", "-z").decode().split("\0"))
    tree = git(directory, "archive", "HEAD", "--", *paths)
    with tarfile.open(fileobj=io.BytesIO(tree)) as source:
        for entry in source:
            relative = entry.name
            entry.name = f"{prefix}/{relative}"
            if relative in changed and entry.isfile():
                file = directory / relative
                if file.exists():
                    add_bytes(archive, entry.name, file.read_bytes().replace(b"\r\n", b"\n"), entry.mode)
            else:
                archive.addfile(entry, source.extractfile(entry) if entry.isfile() else None)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("release", type=int)
    parser.add_argument("--output", type=Path, default=ROOT.parent)
    args = parser.parse_args()
    if args.release < 1:
        parser.error("release must be positive")
    submodule = ROOT / "libraries/libnbtplusplus"
    expected = git(ROOT, "rev-parse", "HEAD:libraries/libnbtplusplus").strip()
    if git(submodule, "rev-parse", "HEAD").strip() != expected:
        parser.error("initialize the libnbtplusplus submodule at the pinned revision")
    name = f"svinlauncher-r{args.release}"
    sources = io.BytesIO()
    with tarfile.open(fileobj=sources, mode="w:gz") as archive:
        add_sources(archive, ROOT, name, [
            "CMakeLists.txt", "COPYING.md", "LICENSE", "buildconfig", "cmake", "launcher",
            "libraries", "program_info", "tests", "tools",
        ])
        add_sources(archive, submodule, f"{name}/libraries/libnbtplusplus", [])
    data = sources.getvalue()
    recipe = (ROOT / "packaging/arch/PKGBUILD.in").read_text(encoding="utf-8")
    recipe = recipe.replace("@RELEASE@", str(args.release)).replace("@SOURCE_SHA256@", hashlib.sha256(data).hexdigest())
    bundle = f"svinlauncher-arch-r{args.release}"
    args.output.mkdir(parents=True, exist_ok=True)
    output = args.output / f"{bundle}.tar.gz"
    with tarfile.open(output, mode="w:gz") as archive:
        add_bytes(archive, f"{bundle}/PKGBUILD", recipe.encode())
        add_bytes(archive, f"{bundle}/{name}.tar.gz", data)
    print(output)


if __name__ == "__main__":
    main()

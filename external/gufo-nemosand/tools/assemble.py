"""Assemble an isolated source module from the pinned model, never the working tree."""
import argparse
import hashlib
import io
import os
import json
import shutil
import subprocess
import tarfile
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
MODEL = "src/models/nemochonk_nano"
LOCK = json.loads((ROOT / "upstream.lock").read_text())


def git(*args):
    return subprocess.check_output(["git", "-C", ROOT.parents[1], *args])


def standard(out):
    spec = LOCK["gufo"] + ":" + MODEL
    if git("rev-parse", spec).decode().strip() != LOCK["model_tree"]:
        raise ValueError("pinned model tree mismatch")
    changed = 0
    with tarfile.open(fileobj=io.BytesIO(git("archive", spec))) as archive:
        for member in archive:
            if member.isdir():
                continue
            if not member.isfile() or member.name.startswith("/") or ".." in Path(member.name).parts:
                raise ValueError(member.name)
            dest = out / member.name
            dest.parent.mkdir(parents=True, exist_ok=True)
            original = data = archive.extractfile(member).read()
            if dest.suffix in {".cpp", ".hip", ".hpp", ".h"}:
                prefix = b'#include "' + MODEL.encode() + b'/'
                data = data.replace(prefix, b'#include "')
                if data != original:
                    changed += 1
            if member.name == "extension.cmake":
                data = data.replace(b"${PROJECT_SOURCE_DIR}", b"${GUFO_EXTENSION_BUILD_ROOT}")
                # Gufo validates each external COMPILE_OPTIONS list item on its own.
                flags = b"${GUFO_CLANG_OPTION}-O3;-Wno-unused-command-line-argument>"
                if data.count(flags) != 1:
                    raise ValueError("unexpected pinned HIP options")
                data = data.replace(flags, b"${GUFO_CLANG_OPTION}-O3>\n"
                                           b"    $<$<COMPILE_LANGUAGE:HIP>:-Wno-unused-command-line-argument>")
            dest.write_bytes(data)
            dest.chmod(member.mode & 0o755)
    if digest(out)[0] != 100 or not changed:
        raise ValueError("incomplete pinned tree")
    print("relocated includes in", changed, "files; CMake root adjusted")


def digest(out):
    h = hashlib.sha256()
    files = sorted(x for x in out.rglob("*") if x.is_file())
    for path in files:
        h.update(path.relative_to(out).as_posix().encode() + bytes([0]))
        h.update(hashlib.sha256(path.read_bytes()).digest())
    return len(files), h.hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base", action="store_true", help="no NemoSand changes")
    args = parser.parse_args()
    BUILD.mkdir(exist_ok=True)
    dest = BUILD / ("base" if args.base else "module")
    with tempfile.TemporaryDirectory(dir=BUILD) as tmp:
        out = Path(tmp) / "src"
        standard(out)
        if not args.base:
            patches = sorted((ROOT / "patches").glob("*.patch"))
            if not patches:
                raise ValueError("no integration patches")
            for patch in patches:
                subprocess.run(["git", "apply", "--whitespace=error", patch], cwd=out,
                               env={"PATH": os.environ["PATH"],
                                    "GIT_CEILING_DIRECTORIES": tmp}, check=True)
            shutil.copytree(ROOT / "nemosand", out / "nemosand")
        print(dest.name, *digest(out))
        if dest.exists():
            dest.rename(Path(tmp) / "old")
        out.rename(dest)


if __name__ == "__main__":
    main()

"""Offline asset qualification. No network access, extraction, or model launch.

Run with the configured paths visible, or pass --models for a /models bind.
The config and its .assets.json receipt must travel together.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parents[1]
HASHES = json.loads((ROOT / "upstream.lock").read_text())["sha256"]
ADAPTER = {
    "ds41_engram_meta.json": None,
    "ds41_token_map.bin": 129280 * 8,
    "adapter_m4mx_slot0_kv_f16.bin": 12288 * 6144 * 2,
    "adapter_m4mx_slot0_gate_f32.bin": 3 * 3072 * 4,
}
ARCHIVE = next(k for k in HASHES if k.endswith(".tar.gz"))


def validate(cfg):
    def keys(obj, required, optional=()):
        if (not isinstance(obj, dict) or set(required) - obj.keys()
                or obj.keys() - set(required) - set(optional)):
            raise ValueError(f"expected {required}, optional {optional}")

    def pair(obj):
        for name in ("alpha", "tau"):
            n = obj[name]
            if type(n) not in (int, float) or not 0 <= n <= 3.4028234663852886e38:
                raise ValueError(f"{name}: invalid strength")

    keys(cfg, ("version", "mode", "engram", "vocab", "adapter_dir", "alpha", "tau"),
         ("phase", "shuffle_seed"))
    if type(cfg["version"]) is not int or cfg["version"] != 1:
        raise ValueError("expected version 1")
    if cfg["mode"] not in ("all", "prefill", "shuffled"):
        raise ValueError("unknown mode")
    if cfg["mode"] == "shuffled":
        seed = cfg.get("shuffle_seed")
        if type(seed) is not int or not 0 <= seed < 2**64:
            raise ValueError("shuffle_seed must be an unsigned 64-bit integer")
    elif "shuffle_seed" in cfg:
        raise ValueError("unexpected shuffle_seed")
    for name in ("engram", "vocab", "adapter_dir"):
        value = cfg[name]
        if not isinstance(value, str) or not value.startswith("/") or "\0" in value:
            raise ValueError(f"{name}: absolute path required")
    pair(cfg)
    phase = cfg.get("phase", {"enabled": False})
    keys(phase, ("enabled",), ("thinking", "answer"))
    if type(phase["enabled"]) is not bool:
        raise ValueError("phase.enabled must be boolean")
    for name in ("thinking", "answer"):
        if phase["enabled"] or name in phase:
            group = phase.get(name)
            keys(group, ("alpha", "tau"))
            pair(group)


def record(path, expected, size=None):
    before = path.stat()
    if not path.is_file() or (size is not None and before.st_size != size):
        raise ValueError(f"{path}: expected {size} B, got {before.st_size} B")
    with path.open("rb") as f:
        digest = hashlib.file_digest(f, "sha256").hexdigest()
    after = path.stat()
    if (before.st_ino, before.st_size, before.st_mtime_ns) != (
            after.st_ino, after.st_size, after.st_mtime_ns):
        raise ValueError(f"{path}: changed during verification")
    if digest != expected:
        raise ValueError(f"{path}: SHA-256 mismatch, got {digest}")
    return dict(basename=path.name, size=after.st_size,
                mtime_ns=after.st_mtime_ns, sha256=digest)


def archive_digests(path):
    record(path, HASHES[ARCHIVE])
    result = {}
    with tarfile.open(path, "r:gz") as archive:
        for member in archive:
            name = Path(member.name).name
            if name not in ADAPTER:
                continue
            if not member.isfile() or name in result:
                raise ValueError(f"ambiguous adapter member {name}")
            size = ADAPTER[name]
            if (size is not None and member.size != size) or (
                    size is None and not 0 < member.size <= 1048576):
                raise ValueError(f"{name}: bad length {member.size}")
            with archive.extractfile(member) as f:
                result[name] = hashlib.file_digest(f, "sha256").hexdigest()
    if result.keys() != ADAPTER.keys():
        raise ValueError(f"missing adapter members: {ADAPTER.keys() - result.keys()}")
    return result


def unique(pairs):
    obj = dict(pairs)
    if len(obj) != len(pairs):
        raise ValueError("duplicate JSON key")
    return obj


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("config", type=Path)
    ap.add_argument("--models", type=Path, help="host path to /models")
    ap.add_argument("--archive", type=Path, help="pinned original adapter archive")
    ap.add_argument("--check-config", action="store_true", help="syntax only, no asset access")
    args = ap.parse_args()
    cfg = json.loads(args.config.read_text(), object_pairs_hook=unique)
    validate(cfg)
    if args.check_config:
        print("configuration only: OK")
        return
    if not args.archive:
        ap.error("--archive is required for asset verification")

    def local(name):
        p = Path(cfg[name])
        if not args.models:
            return p
        dest = (args.models / p.relative_to("/models")).resolve()
        if not dest.is_relative_to(args.models.resolve()):
            raise ValueError(f"{p} is outside /models")
        return dest

    hashes = archive_digests(args.archive)
    result = {k: record(local("adapter_dir") / k, value, ADAPTER[k])
              for k, value in hashes.items()}
    for role, size, ending in (("vocab", 5782365, "00001-of-00006.gguf"),
                               ("engram", 208902215392, "engram-Q8_0.gguf_file")):
        expected = next(v for k, v in HASHES.items() if k.endswith(ending))
        result[role] = record(local(role), expected, size)
    receipt = Path(str(args.config) + ".assets.json")
    with tempfile.NamedTemporaryFile(mode="w", dir=receipt.parent, delete=False) as out:
        json.dump(result, out, sort_keys=True, indent=2)
        out.write("\n")
    os.replace(out.name, receipt)
    print(receipt)


if __name__ == "__main__":
    main()

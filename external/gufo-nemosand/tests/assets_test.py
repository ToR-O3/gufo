"""Unit checks with only tiny files and synthetic data. Never invokes Gufo."""
import hashlib
import io
import json
import sys
import tarfile
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import prepare_assets as assets


class OfflineTest(unittest.TestCase):
    def setUp(self):
        self.valid = dict(version=1, mode="all", engram="/models/table", vocab="/models/vocab",
                          adapter_dir="/models/adapter", alpha=0.8, tau=0.05)

    def test_invalid_options(self):
        for bad in (dict(mode="bad"), dict(engram="relative"), dict(vocab=None),
                    dict(tau=-1), dict(alpha=float("inf")), dict(alpha=True),
                    dict(version=2), dict(extra=True), dict(mode="shuffled"),
                    dict(mode="shuffled", shuffle_seed=2**64), dict(shuffle_seed=0),
                    dict(phase={"enabled": 1}), dict(phase={"enabled": True}),
                    dict(phase={"enabled": False, "answer": {"tau": 0}})):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                assets.validate({**self.valid, **bad})
        with self.assertRaises(ValueError):
            json.loads('{"alpha":1,"alpha":2}', object_pairs_hook=assets.unique)

    def test_modes(self):
        strength = {"alpha": 0, "tau": 0.125}
        phase = {"enabled": True, "answer": strength, "thinking": strength}
        for additions in ({}, {"phase": phase}, {"mode": "prefill"},
                          {"mode": "shuffled", "shuffle_seed": 2**64 - 1}):
            assets.validate({**self.valid, **additions})

    def test_corruption(self):
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / "input"
            p.write_bytes(b"abc")
            sha = hashlib.sha256(b"abc").hexdigest()
            self.assertEqual(assets.record(p, sha, 3)["size"], 3)
            with self.assertRaises(ValueError):
                assets.record(p, sha, 4)
            p.write_bytes(b"xyz")
            with self.assertRaises(ValueError):
                assets.record(p, sha, 3)

    def test_archive(self):
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "archive.tar.gz"
            for entries in (["a", "b"], ["a"], ["a", "b", "b"]):
                with tarfile.open(path, "w:gz") as t:
                    for k in entries:
                        item = tarfile.TarInfo("assets/" + k)
                        item.size = 1
                        t.addfile(item, io.BytesIO(k.encode()))
                with patch.object(assets, "ADAPTER", {"a": 1, "b": None}), \
                     patch.dict(assets.HASHES, {assets.ARCHIVE: hashlib.sha256(path.read_bytes()).hexdigest()}):
                    if len(entries) == 2:
                        self.assertEqual(assets.archive_digests(path)["a"], hashlib.sha256(b"a").hexdigest())
                    else:
                        with self.assertRaises(ValueError):
                            assets.archive_digests(path)

    def test_assembly(self):
        base = ROOT / "build/base"
        module = ROOT / "build/module"
        moved = {p.relative_to(base) for p in base.rglob("*")
                 if p.is_file() and (module / p.relative_to(base)).read_bytes() != p.read_bytes()}
        self.assertEqual({str(p) for p in moved}, {
            "extension.cmake", "extension.json", "nemochonk_runner.cpp",
            "hip/nemochonk_kernels.hip", "hip/nemochonk_kernels.hpp",
            "tests/cache/nemochonk_cache_test.cpp", "tests/oracle/nemochonk_oracle.cpp",
            "tests/oracle/nemochonk_batch_check.cpp", "tests/oracle/nemochonk_spec_check.cpp",
            "nemochonk_engine.cpp", "nemochonk_engine.hpp", "nemochonk_state_layout.hpp",
            "nemochonk_speculative.cpp", "nemochonk_speculative.hpp"})
        manifest = json.loads((module / "extension.json").read_text())
        standard = json.loads((base / "extension.json").read_text())
        for key in ("name", "providers", "models", "depends"):
            self.assertEqual(manifest[key], standard[key])
        self.assertEqual(manifest["options"][1:], standard["options"])
        self.assertEqual(manifest["options"][0]["name"], "--nemosand-config")
        # A preview is drawn on a host copy even when phases are disabled.
        runner = (module / "nemochonk_runner.cpp").read_text()
        layout = (module / "nemochonk_state_layout.hpp").read_text()
        self.assertIn("kRowsPerChunk = 2048;", layout)
        self.assertIn('" chunk_rows:" << kRowsPerChunk', runner)
        self.assertIn("resources->reassignment_batch_size = 16;", runner)
        save = runner.split("st.pending = selection;", 1)[1].split("st.preview_draw =", 1)[0]
        self.assertNotIn("if (", save)
        self.assertIn("st.preview_draw = sampler.SaveDrawState();", runner)
        cmake = (module / "extension.cmake").read_text()
        for file in (ROOT / "nemosand").iterdir():
            name = file.relative_to(ROOT)
            self.assertEqual((module / name).read_bytes(), file.read_bytes())
            if file.suffix in (".cpp", ".hip"):
                self.assertEqual(cmake.split().count(str(name)), 1)

    def test_pins(self):
        self.assertTrue(all(len(bytes.fromhex(h)) == 32 for h in assets.HASHES.values()))
        model = json.loads((ROOT / "build/base/models.lock.json").read_text())
        for name, digest in assets.HASHES.items():
            if name.startswith("NemoChonk"):
                self.assertIn(digest, json.dumps(model))


if __name__ == "__main__":
    unittest.main()

import importlib.util
import unittest
from pathlib import Path

spec = importlib.util.spec_from_file_location(
    "prepare_effort", Path(__file__).resolve().parents[1] / "tools/prepare_effort.py")
tool = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tool)


class Preparation(unittest.TestCase):
    def test_preserves_prefix_and_does_not_mutate_request(self):
        request = dict(model="bench", messages=[dict(role="user", content="日本語")],
                       reasoning_effort="low", stream=True, stream_options={"include_usage": True},
                       tools=[], max_tokens=128)
        warm = tool.prepare(request, "high")
        self.assertEqual(request["reasoning_effort"], "low")
        self.assertEqual(request["max_tokens"], 128)
        self.assertEqual(warm["messages"], request["messages"])
        self.assertEqual(warm["tools"], [])
        self.assertEqual(warm["reasoning_effort"], "high")
        self.assertEqual(warm["max_tokens"], 1)
        self.assertTrue(warm["cache_capture"])
        self.assertFalse(warm["stream"] or warm["cache_persist"])
        self.assertNotIn("stream_options", warm)

    def test_rejects_read_only_or_bad_history(self):
        request = dict(model="bench", messages=[dict(role="user", content="example")])
        with self.assertRaises(ValueError):
            tool.prepare(dict(request, cache_capture=False), "high")
        with self.assertRaises(ValueError):
            tool.prepare(dict(request, messages=[dict(role="assistant", content="a")]), "max")
        with self.assertRaises(ValueError):
            tool.prepare(request, "unknown")


if __name__ == "__main__":
    unittest.main()

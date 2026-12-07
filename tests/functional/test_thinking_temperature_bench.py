import contextlib
import csv
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import io
import json
from pathlib import Path
import tempfile
import threading
import unittest
from urllib.error import HTTPError

import thinking_temperature_bench as bench


class ThinkingTemperatureBenchTests(unittest.TestCase):
    def test_grade_final_answer(self):
        self.assertEqual(bench.final_answer(r"Total: $147+147 = 294$.", "aime-2024"), 294)
        self.assertEqual(bench.final_answer(r"Work 1, then \boxed{007}.", "aime-2024"), 7)
        self.assertEqual(bench.final_answer(r"\boxed{\text{C}}", "gpqa-diamond"), "C")
        self.assertIsNone(bench.final_answer("I considered option C but cannot decide.", "gpqa-diamond"))
        self.assertEqual(bench.repetition("one two three four five six seven eight " * 4)[1], True)
        self.assertFalse(bench.repetition("one two three")[1])

    def test_gpqa_choices_and_full_split(self):
        fields = ["Question", "Correct Answer", "Incorrect Answer 1",
                  "Incorrect Answer 2", "Incorrect Answer 3"]
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "gpqa_diamond.csv"
            with path.open("w", encoding="utf-8", newline="") as stream:
                writer = csv.writer(stream)
                writer.writerow(fields)
                writer.writerow(["Question 1?", "yes", "no", "maybe", "unknown"])
            with self.assertRaisesRegex(ValueError, "198 distinct"):
                bench.load_cases("gpqa-diamond", path)
            with path.open("a", encoding="utf-8", newline="") as stream:
                csv.writer(stream).writerows([f"Question {i}?", "yes", "no", "maybe", "unknown"]
                                            for i in range(2, 199))
            data = bench.load_cases("gpqa-diamond", path)
        self.assertEqual(len(data["cases"]), 198)
        item = data["cases"][0]
        prompt, answer = bench.problem("gpqa-diamond", item, 42)
        self.assertIn(f"{answer}. yes", prompt)
        self.assertEqual(bench.problem("gpqa-diamond", item, 42), (prompt, answer))

    def test_http_pairing_and_restart(self):
        requests = []
        props = {
            "model_alias": "test", "model_path": "/model", "build_info": "test-build",
            "total_slots": 1, "default_generation_settings": {
                "n_ctx": 4096, "params": {"max_tokens": 16}},
        }

        class ServerHandler(BaseHTTPRequestHandler):
            validates_temperature = False

            def log_message(self, *args):
                pass

            def reply(self, status, content):
                data = json.dumps(content).encode()
                self.send_response(status)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                self.wfile.write(data)

            def do_GET(self):
                self.reply(200, props)

            def do_POST(self):
                body = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
                if self.path.endswith("/input_tokens"):
                    if self.validates_temperature:
                        self.reply(400, {"error": {"code": "invalid_thinking_temperature"}})
                    else:
                        self.reply(200, {"input_tokens": 10})
                    return
                requests.append(body)
                if len(requests) == 2:
                    self.reply(503, {"error": "interrupted"})
                    return
                phase = body["thinking_temperature"] == 0.93
                first = body["messages"][0]["content"].startswith("First")
                finish = "length" if phase and first else "stop"
                tokens = 16 if finish == "length" else 10
                self.reply(200, {
                    "model": "test", "choices": [{"finish_reason": finish, "message": {
                        "content": "7" if first else "5", "reasoning_content": "Test reasoning.",
                    }}],
                    "usage": {"completion_tokens": tokens,
                              "completion_tokens_details": {"reasoning_tokens": 8}},
                })

        with ThreadingHTTPServer(("127.0.0.1", 0), ServerHandler) as server, \
                tempfile.TemporaryDirectory() as temp, contextlib.redirect_stdout(io.StringIO()):
            thread = threading.Thread(target=server.serve_forever, daemon=True)
            thread.start()
            try:
                output = Path(temp)
                data = {"cases": [
                    {"id": "60", "question": "First item.", "answer": "007"},
                    {"id": "61", "question": "Second item.", "answer": "005"},
                ]}
                plan = {"suite": "aime-2024", "model": "test", "max_completion_tokens": 16,
                        "seeds": [42], "base_url": f"http://127.0.0.1:{server.server_port}",
                        "questions": 2, "dataset_sha256": bench.digest(data), "attempts": 10}
                with self.assertRaisesRegex(ValueError, "does not validate thinking_temperature"):
                    bench.run_trials(output, data, plan)
                self.assertEqual(requests, [])
                ServerHandler.validates_temperature = True
                with self.assertRaises(HTTPError):
                    bench.run_trials(output, data, plan)
                self.assertFalse(bench.read(output / "summary.json")["complete"])
                self.assertTrue((output / "last-error.json").exists())

                bench.run_trials(output, data, plan)
                summary = bench.read(output / "summary.json")
                self.assertTrue(summary["complete"])
                self.assertTrue(summary["valid_for_comparison"])
                self.assertEqual(summary["attempts"], 10)
                self.assertEqual(summary["paired_outcomes"]["fixed-060 -> phase-093"],
                                 {"correct -> correct": 1, "correct -> length": 1})
                self.assertEqual(summary["conditions"]["phase-093"]["accuracy_on_completed"], 1)
                self.assertEqual(summary["conditions"]["phase-093"]["accuracy"], .5)
                self.assertEqual(requests[1], requests[2])
                conditions = [(r["thinking_temperature"], r["temperature"])
                              for r in requests]
                self.assertEqual(conditions, [(0.60, 0.60), (0.90, 0.90), (0.90, 0.90),
                                              (1.00, 1.00), (0.90, 0.60), (0.93, 0.60),
                                              (0.90, 0.90), (1.00, 1.00), (0.90, 0.60),
                                              (0.93, 0.60), (0.60, 0.60)])
                for group in (requests[:6], requests[6:]):
                    shared = [{k: v for k, v in r.items()
                               if k not in ("temperature", "thinking_temperature")} for r in group]
                    self.assertTrue(all(r == shared[0] for r in shared))
            finally:
                server.shutdown()
                thread.join()


if __name__ == "__main__":
    unittest.main()

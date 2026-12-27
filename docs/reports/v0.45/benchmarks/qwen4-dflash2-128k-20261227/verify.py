"""Recompute the additional Qwen4 decode tables with Python 3.10+."""

import csv
import json
import statistics
from collections import defaultdict
from pathlib import Path


def check(path):
    summary = json.loads((path / "summary.json").read_text())
    fixtures = json.loads((path / "fixtures.json").read_text())
    with (path / "requests.csv").open(newline="") as f:
        requests = list(csv.DictReader(f))
    with (path / "cycles.csv").open(newline="") as f:
        cycles = list(csv.DictReader(f))

    groups = defaultdict(list)
    ar = {}
    for row in requests:
        run, key = row["id"], row["key"]
        _, _, model, suite, mode = run.split("-")
        ref = fixtures["custom" if suite.startswith("x") else model][key]
        assert row["input"] == ref["request"]
        assert int(row["request_id"]) == ref["id"]
        if suite.startswith("x") and mode == "ar":
            ar[model, row["input"]] = row["response"]
        if suite.startswith("x") and model == "unsloth":
            assert row["response"] == ar[model, row["input"]]
        else:
            assert row["response"] == ref["sha"]
        if key[0] in "slr":
            assert int(row["tokens"]) == 128
            assert (int(row["draft"]) > 0) == (mode != "ar")
            if key[0] in "lr":
                assert int(row["cached"]) > 125000
            groups[row["stage"], run, key[0]].append(row)
        else:
            assert int(row["tokens"]) == (16 if key == "warm" else 8)

    for row in requests:
        if row["key"][0] != "l":
            continue
        model = row["id"].split("-")[2]
        if model == "custom" or row["stage"] == "validate":
            assert row["response"] == ar[model, row["input"]]
    total = sum(map(len, groups.values()))
    assert total == summary["answers"] == len(requests) - summary["warmups"]
    traced = 0
    for trial in summary["trials"]:
        for key, result in trial["measurements"].items():
            rows = groups.pop((trial["stage"], trial["id"], key))
            assert [row["key"] for row in rows] == [key + i for i in "123"]
            elapsed = sum(float(row["predicted_ms"]) for row in rows)
            median = statistics.median(float(row["predicted_per_second"]) for row in rows)
            assert abs(median - result["median"]) < 0.001
            assert abs(384000 / elapsed - result["aggregate"]) < 0.001
            for name in ("draft", "accepted", "rounds", "tokens"):
                assert sum(int(row[name] or 0) for row in rows) == result[name]
            if "trace" not in result:
                continue
            data = [c for c in cycles if c["run"] == trial["id"] and c["key"][0] == key]
            trace = result["trace"]
            traced += len(data)
            assert len(data) == trace["cycles"]
            assert sum(int(c["keep"]) for c in data) + trace["bypassed_tokens"] == 384
            for col, label in (("width", "verified"), ("keep", "kept")):
                counts = [sum(int(c[col]) > i for c in data) for i in range(1, 8)]
                assert counts == trace[label]
            assert sum(trace["kept"]) == result["accepted"]
            assert sum(trace["verified"]) == result["draft"]
            for field in ("prep", "forward", "finish", "wait"):
                ms = sum(float(c[field + "_us"]) for c in data) / 1000
                assert abs(ms - trace[field]) < 0.01
            if trace["raw"]:
                assert sum(int(c["raw"]) for c in data) == trace["raw"]
                assert [sum(int(c["matched"]) > i for c in data) for i in range(7)] == trace["possible"]
    assert not groups and traced == len(cycles)
    for tag in ("base", "adaptive"):
        rows = [r for r in requests if r["stage"] == "validate" and r["key"][0] == "l"
                and r["id"].endswith("dflash2") and f"-{tag}-custom-" in r["id"]]
        assert len(rows) == 6
        print(tag, "median %.2f, aggregate %.2f" % (
            statistics.median(float(r["predicted_per_second"]) for r in rows),
            768000 / sum(float(r["predicted_ms"]) for r in rows)))
    for row in summary["applicability_checks"]:
        ref, = [r for r in requests if r["stage"] == "validate"
                and r["id"] == row["expected_run"] and r["key"] == row["request"]]
        assert all(row[name] == ref[name] for name in ("input", "response"))
        matches = all(row[name] == int(ref[name]) for name in ("draft", "accepted", "rounds"))
        assert matches == row["match"] == (row["stage"] == "confirm" or "unsloth" in row["id"])
    assert all(s["ready"] and s["settings_equal"] and s["reply"] for s in summary["restored"].values())
    print(f"Verified {total} responses and {traced} cycles")


if __name__ == "__main__":
    check(Path(__file__).resolve().parent)

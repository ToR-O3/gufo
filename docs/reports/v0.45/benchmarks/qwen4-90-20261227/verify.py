"""Check exported Qwen4 runs, full-output hashes and draft ranks without a GPU."""

import csv
import json
import math
from collections import Counter, defaultdict
from pathlib import Path
from statistics import median

ROOT = Path(__file__).resolve().parent


def read(name):
    with (ROOT / name).open(encoding="utf-8", newline="") as f:
        return list(csv.DictReader(f))


def verify_ranks():
    reference = None
    for name in ["custom", "inco", "inco8"]:
        path = ROOT / f"rank-{name}.csv"
        rows = read(path.name)
        assert Counter(x["question"] for x in rows) == {"1": 126, "2": 126, "3": 126}
        answers = {(x["question"], x["pos"]): x["answer"] for x in rows}
        assert len(answers) == 378 and (reference is None or reference == answers)
        reference = answers
        for x in rows:
            assert int(x["scale0"]) == (x["before"] == x["answer"])
            assert int(x["scale1"]) == (x["chosen"] == x["answer"])
            assert x["correct"] == x["scale1"]
            assert x["q6win"] == x["scale0"]
        counts = {k: sum(int(x[k]) for x in rows)
                  for k in ("in64", "in16", "q6win", "scale0", "scale1")}
        print(path.name, counts)
    assert reference is not None


def verify():
    fixtures = json.loads((ROOT / "fixtures.json").read_text())
    summary = read("runs.csv")
    groups = defaultdict(list)
    outputs = 0
    for x in read("requests.csv"):
        key = x["key"]
        assert x["input"] == fixtures[key]["request"]
        assert x["response"] == fixtures[key]["sha"]
        assert x["match"] == "True"
        if key[0] in "slr":
            assert int(x["tokens"]) == 128
            outputs += 1
            if "-rank-" in x["run"] and key.startswith("l"):
                assert int(x["draft"]) == 0
            elif "-rank-" not in x["run"]:
                assert (int(x["draft"]) > 0) == (not x["run"].endswith("-ar"))
            assert 0 <= int(x["accepted"]) <= int(x["draft"])
            speed = 128000 / float(x["predicted_ms"])
            assert abs(float(x["predicted_per_second"]) - speed) < 0.01
        if key.startswith("l"):
            assert int(x["cached"]) == 131121
            assert int(x["physical_execution_width"]) == 1
            groups[x["phase"], x["run"]].append(x)

    assert len(summary) == len(groups)
    assert set(groups) == {(x["phase"], x["run"]) for x in read("build-memory.csv")}
    for item in summary:
        triplet = groups.pop((item["phase"], item["run"]))
        assert [x["key"] for x in triplet] == ["l1", "l2", "l3"]
        for field in ("accepted", "draft"):
            assert sum(int(x[field]) for x in triplet) == int(item[field])
        rates = [float(x["predicted_per_second"]) for x in triplet]
        for x, speed in zip(triplet, rates):
            assert math.isclose(float(item[x["key"]]), speed, abs_tol=0.001)
        pooled = 384000 / sum(float(x["predicted_ms"]) for x in triplet)
        assert math.isclose(float(item["pooled"]), pooled, abs_tol=0.001)
        assert math.isclose(float(item["median"]), median(rates), abs_tol=0.001)
    assert len(summary) == 55 and outputs == 177
    verify_ranks()
    tails = Counter((x["run"].split("-")[1], int(x["rows"]))
                    for x in read("tail.csv") if int(x["pos"]) >= 133156)
    assert tails == {("mtp", 3): 41, ("mtp", 4): 1, ("last", 2): 94,
                     ("last", 3): 41, ("last", 4): 1}
    failed = [x["job"] for x in read("checks.csv") if int(x["rc"])]
    assert failed == ["7-check-four-test"]
    for group, runs in {
        "Q4_K_M before": [("again", 11), ("q8", 20)],
        "Q4_K_M after": [("again", 12), ("q8", 19)],
        "MTP": [("s1", 5), ("again", 6), ("again", 9), ("q8", 4), ("q8", 9)],
    }.items():
        subset = [x for x in read("requests.csv") if x["key"].startswith("l")
                  and (x["phase"], int(x["run"][:2])) in runs]
        assert len(subset) == 3 * len(runs)
        rates = [float(x["predicted_per_second"]) for x in subset]
        ms = sum(float(x["predicted_ms"]) for x in subset)
        print(group, f"median {median(rates):.2f}, pooled {128000 * len(subset) / ms:.2f},"
                     f" at least 90 tok/s {sum(r >= 90 for r in rates)}/{len(subset)}")
    print(len(summary), "runs,", outputs, "outputs of length 128 including diagnostics")


if __name__ == "__main__":
    verify()

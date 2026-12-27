"""Verify the published request, pairing, kernel and wait records offline."""
import csv
from collections import Counter
from math import isclose
from pathlib import Path
from statistics import median, mean

root = Path(__file__).resolve().parent


def read(name):
    with (root / name).open(encoding="utf-8") as f:
        return list(csv.DictReader(f))


def close(a, b):
    assert isclose(float(a), b, rel_tol=1e-7), (a, b)


def key(x):
    return x["phase"], x["run"]


req = read("requests.csv")
runs = read("runs.csv")
builds = read("build-memory.csv")
assert len(builds) == len(set(map(key, builds)))
assert set(map(key, req)) == set(map(key, builds)) == set(map(key, runs))
pairs = {}
binaries = {}
for b in builds:
    assert binaries.setdefault(b["tag"], b["sha256"]) == b["sha256"]
    assert 0 < int(b["hip_peak"]) < int(b["hip_total"])
for row in req:
    assert pairs.setdefault(row["input"], row["response"]) == row["response"]
    assert row["mode"] == "ar" or row["match"] == "True"
    if int(row["tokens"]) != 128:
        continue
    close(row["predicted_per_second"], 128000 / float(row["predicted_ms"]))
    assert int(row["physical_execution_width"]) == 1
    if row["key"].startswith("l"):
        assert int(row["cached"]) > 125000
        assert row["ar_equal"] == "True"
    assert 0 <= int(row["accepted"]) <= int(row["draft"])
    assert (row["mode"] == "ar") == (int(row["draft"]) == 0)
assert sum(int(r["tokens"]) == 128 for r in req) == len(runs) * 3
for run in runs:
    data = [x for x in req if key(x) == key(run) and x["key"].startswith(run["group"])]
    assert [x["key"] for x in data] == [run["group"] + str(i) for i in range(1, 4)]
    rates = [float(x["predicted_per_second"]) for x in data]
    for i, rate in enumerate(rates, 1):
        close(run[f"q{i}"], rate)
    for k, fn in (("minimum", min), ("maximum", max), ("median", median), ("mean", mean)):
        close(run[k], fn(rates))
    ms = sum(float(x["predicted_ms"]) for x in data)
    close(run["ms"], ms)
    close(run["pooled"], 384000 / ms)
    for k in ("draft", "accepted", "rounds"):
        close(run[k], sum(int(x[k] or 0) for x in data))

checks = read("checks.csv")
micro = read("micro.csv")
summary = read("micro-summary.csv")
assert len(checks) == len(summary) == 56 and len(micro) == 336
assert all(int(x["unequal"]) == 0 for x in checks)
for s in summary:
    dims = ("test", "k", "rows", "width", "variant")
    matches = [x for x in micro if all(s[k] == x[k] for k in dims)]
    assert {int(x["round"]) for x in matches} == set(range(6))
    close(s["median"], median(float(x["microseconds"]) for x in matches))
assert len(read("replay.csv")) == 54
br = read("branch.csv")
assert (len(br), sum(int(x["second"]) for x in br), sum(int(x["lost"]) for x in br)) == (105, 11, 29)
sub = [x for x in br if float(x["p2"]) > float(x["tail"])]
assert (len(sub), sum(int(x["second"]) - int(x["lost"]) for x in sub)) == (6, 0)
print("Requests", len(req), "answers", 3 * len(runs), "by phase", Counter(r["phase"] for r in req if int(r["tokens"]) == 128))
print("Kernel checks", len(checks), "timings", len(micro), "branch positions", len(br))

# The same inputs are compared in both orders. Check each pair individually.
comparisons = read("pairs.csv")
assert len(comparisons) == 36
by_run = {key(r): r for r in runs if r["group"] == "l"}
for p in comparisons:
    before, after = [by_run[p["phase"], p[k]] for k in ("baseline", "candidate")]
    assert before["tag"] == "ref" and after["tag"] == p["trial"]
    assert before["mode"] == after["mode"] == p["mode"]
    for k, row in (("before", before), ("after", after)):
        close(p[k], float(row["q" + p["question"]]))
    close(p["delta_pct"], 100 * (float(p["after"]) / float(p["before"]) - 1))
waits = read("waits.csv")
assert len(waits) == 12
windows = {}
for x in waits:
    run = by_run["waits", x["run"]]
    close(x["speed"], float(run["q" + x["key"][1]]))
    close(x["speed"], 128000 / float(x["decode_ms"]))
    assert int(x["calls"]) > 0 and float(x["wait_ms"]) > 0
    group = windows.setdefault((run["suite"], x["key"]), {})
    assert run["tag"] not in group
    group[run["tag"]] = x
assert len(windows) == 6
for g in windows.values():
    assert g["normal"]["rows"] == g["early"]["rows"]
    assert float(g["normal"]["wait_ms"]) > float(g["early"]["wait_ms"])
assert {r["suite"] for r in runs if r["phase"] == "finish"} == {"l", "hl"}
assert len(runs) == 50
print("Paired comparisons", len(comparisons), "wait windows", len(windows))

# Decode timing for the main comparison excludes the instrumented binaries
# and the two different held-out histories.
answers = [r for r in req if int(r["tokens"]) == 128]
gathers = read("engram.csv")
assert len(answers) == len(gathers) == 150
index = {(*key(r), r["key"]): r for r in answers}
assert len(index) == len(answers)
for r in gathers:
    assert (*key(r), r["key"]) in index
    assert int(r["ngram_rows"]) == sum(
        int(r[k]) for k in ("ngram_dedup_rows", "ngram_cache_hits", "ngram_disk_reads")
    )
with (root.parent / "qwen4-90-20261227" / "requests.csv").open(encoding="utf-8") as f:
    oracle = {r["input"]: r["response"] for r in csv.DictReader(f)
              if r["run"].endswith("-ar") and r["match"] == "True"}
oracle.update({r["input"]: r["response"] for r in answers if r["mode"] == "ar"})
long = [r for r in answers if r["key"].startswith("l")]
assert len(long) == 123
assert all(oracle[r["input"]] == r["response"] and int(r["cached"]) == 131121 for r in long)
for mode, count, rate in (("dflash2", 42, 76.53), ("mtp", 39, 81.97)):
    regular = [r for r in long if r["suite"] == "l" and r["phase"] != "waits"
               and r["mode"] == mode]
    ref = [r for r in regular if r["tag"] == "ref"]
    assert len(regular) == count and len(ref) == 18
    assert max(float(r["predicted_per_second"]) for r in regular) < 90
    ms = sum(float(r["predicted_ms"]) for r in ref)
    assert round(128000 * len(ref) / ms, 2) == rate
    print(mode, "baseline", rate, "tok/s", "required reduction", round(ms / 6 - 384000 / 90), "ms")

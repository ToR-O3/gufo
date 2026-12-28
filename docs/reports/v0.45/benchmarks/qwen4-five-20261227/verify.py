import json
from collections import defaultdict
from pathlib import Path


def read(path):
    return json.loads(path.read_text(encoding="utf-8"))


def check(report):
    fixtures = read(report / "fixtures.json")
    results = read(report / "summary.json")
    groups = defaultdict(list)
    total = 0
    for line in (report / "requests.jsonl").read_text().splitlines():
        row = json.loads(line)
        if row["i"] < 0:
            assert row["tokens"] == 1
            continue
        stage = row["stage"]
        run = row["run"]
        name = run.split("-")[2]
        ref = fixtures[name][row["key"]]
        assert ref["id"] == row["id"]
        assert ref["request"] == row["input"]
        assert ref["sha"] == row["response"] and row["match"]
        if row["key"] == "d66":
            assert row["tokens"] == 68 and row["finish"] == "stop"
        else:
            assert row["tokens"] == ref["max_tokens"]
        if row["tokens"] == 128:
            total += 1
            if stage != "interrupted":
                groups[stage, run].append(row)
    assert total == results["counts"]["all_128"]
    assert sum(map(len, groups.values())) == results["counts"]["main_128"]
    for stage, data in results["stages"].items():
        assert data["normal_service"]["restored_same_config"]
        for run in data["runs"]:
            rows = groups.pop((stage, run["name"]))
            assert (sum(x["draft"] for x in rows) > 0) == (run["mode"] == "mtp")
            assert sum(v["n"] for v in run["performance"].values()) == len(rows)
            for key, expected in run["performance"].items():
                sample = [x for x in rows if x["key"].startswith(key)]
                assert len(sample) == expected["n"]
                if key in ("r", "p"):
                    assert all(x["physical_execution_width"] == len(sample) for x in sample)
                    elapsed = max(x["start_offset_ms"] + x["wall"] for x in sample)
                    elapsed -= min(x["start_offset_ms"] for x in sample)
                    assert abs(128000 * len(sample) / elapsed - expected["batch_tps"]) < 0.001
                else:
                    elapsed = sum(x["predicted_ms"] for x in sample)
                    assert abs(128000 * len(sample) / elapsed - expected["decode"]) < 0.001
                    for field in ("draft", "accepted", "rounds"):
                        assert sum(x[field] for x in sample) == expected[field]
                    if key == "l":
                        cached = 131121 if run["model"] == "custom" else 131137
                        assert all(x["cached"] == cached for x in sample)
    assert not groups
    print("Verified", total, "full responses")


if __name__ == "__main__":
    check(Path(__file__).resolve().parent)

"""Replay original local captures. Counts describe old evidence, never v0.44."""
import argparse
from collections import defaultdict
import json
from zipfile import ZipFile
from pathlib import Path

from cases import INPUTS, FOLLOW, chat, difference, evidence, load, raw, require, stages
from compare import profile, sha, within


def archived_chat(path, model, expected):
    body = profile(model)
    rows = defaultdict(list)
    for file in sorted(path.glob("*.request.json")):
        if load(file) != body:
            continue
        key = file.name.split(".")[0]
        job = load(path / f"{key}.meta.json")["stage"]["job"]
        if job not in expected and job != "multi-ar-c1":
            continue
        mode = "mtp" if "mixed" in job else "off"
        width = int(job.split("-c")[-1])
        data = (path / f"{key}.response").read_bytes()
        row = chat(data, 2040 if model == "flash" else 2039, 128, width, mode)
        rows[job].append((key, row))
    solo = rows["multi-ar-c1"]
    require(solo and all(not difference(solo[0][1], r) for _, r in solo), f"{path}: AR control")
    for job, (total, expected_bad) in expected.items():
        bad = [(k, difference(solo[0][1], r)) for k, r in rows[job] if difference(solo[0][1], r)]
        print(path.parent.parent.name, model, job, f"{len(bad)}/{len(rows[job])} divergent", bad[:1])
        require((len(rows[job]), len(bad)) == (total, expected_bad), f"{path}: {job}")


def archived_raw(path, model, case):
    rows = {}
    for stage in stages(model, case):
        evidence((path / f"{stage.name}.log").read_text(errors="replace"), stage)
        for group in stage.groups:
            for key in group:
                rows[key] = raw((path / f"{key}.json").read_bytes(), key)
    if case == "cache":
        prompt = (INPUTS / "cache.txt").read_text()
        require(prompt == (path / "prompt.txt").read_text() and
                prompt + rows["cold"]["text"] + FOLLOW == (path / "follow.txt").read_text(),
                "cache fixture differs")
    issues = within(case, rows)
    print(path.name, case, issues or "matched")
    expected = ["ram-follow vs fresh: token piece #42", "disk vs fresh: token piece #42"]
    require(issues == (expected if model == "unsloth" and case == "cache" else []),
            "different archive outcome")


def archived_orca_split(root):
    # Original mixed C8 input, 2026-12-05. This archive has hashes, not token IDs.
    path = root.parent / "reports/qwen4-orca-mix33g-20261205/raw-evidence.zip"
    with ZipFile(path) as archive:
        solo = json.loads(archive.read("orca-external-single-references.json"))
        groups = json.loads(archive.read("orca-external-bench.json"))["rounds"]
    require(len(solo) == 8 and sha(INPUTS / "split.txt") == solo[7]["prompt_sha256"],
            "original document 8 differs")
    bad = []
    waves = [group["requests"] for group in groups if len(group["requests"]) == 8]
    require(len(waves) == 4, "incomplete mixed split archive")
    for i, wave in enumerate(waves):
        require(sorted(r["index"] for r in wave) == list(range(8)), "missing or duplicate input")
        for row in wave:
            j = row["index"]
            require(row["prompt_sha256"] == solo[j]["prompt_sha256"], "mixed prompt mismatch")
            if row["completion_sha256"] != solo[j]["completion_sha256"]:
                bad.append((i + 1, j + 1))
    require(bad == [(3, 8)], "different mixed split failure")
    print("original Orca C8 divergent output hash (wave, document)", bad)


def replay(root):
    archived_orca_split(root)
    mtp = {f"multi-mixed-c{w}": (3 * w, 3 * w) for w in (4, 6, 8)}
    fixed = {job: (n, 0) for job, (n, _) in mtp.items()}
    archived_chat(root / "v0390-gdn-ar-c8-20261203/b1-2-v039-before/http",
                  "flash", {"multi-ar-c8": (8, 0)})
    archived_chat(root / "v0410-review-20261210/orca/http", "orca", mtp)
    archived_chat(root / "v0410-qwen4-verified-20261210/orca/http", "orca", fixed)
    for model, width in (("orca", 6), ("unsloth", 2)):
        job = f"multi-ar-c{width}"
        archived_chat(root / "v0420-review-20261217" / model / "http", model,
                      {job: (width * 3, 1), **(fixed if model == "orca" else {})})
        archived_chat(root / "v0420-gdn-20261217" / model / "http", model,
                      {job: (width * 3, 0)})
    archive = root / "v0430-bf16-review-20261221"
    require(load(archive / "prompts.json")[0] == (INPUTS / "split.txt").read_text(),
            "split fixture differs")
    for model in ("orca", "unsloth"):
        for case in ("split", "cache"):
            archived_raw(archive / f"{model}-final-all", model, case)
    # Trial without an actual split. Keep only its first complete wave.
    log = (archive / "orca-sdma0-bf16-split/ar.log").read_text()
    lines = []
    count = 0
    for line in log.splitlines():
        lines.append(line)
        if "event=completed" in line and "path=/v1/completions " in line:
            count += 1
            if count == 9:
                break
    try:
        evidence("\n".join(lines), next(stages("orca", "split")))
    except ValueError as exc:
        if "no proven 512" not in str(exc):
            raise
        print("unexercised split correctly excluded")
    else:
        raise ValueError("accepted a run without a split")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    replay(parser.parse_args().archive)

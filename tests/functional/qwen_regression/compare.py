"""Read-only verification of a Qwen capture or a matched pair. No live client."""
import argparse
import hashlib
import json
import math
import re
import sys
from collections import Counter
from pathlib import Path

from cases import (INPUTS, chat, check_gdn, command, difference, evidence, first, load,
                   raw, reference_key, request, require, stages)
from diagnostic import attach


def sha(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def protocol():
    names = ("capture.py", "cases.py", "compare.py", "diagnostic.py", "diagnostic.patch")
    return {name: sha(INPUTS.parent / name) for name in names}


def files(root):
    # Large disk cache payloads are not inputs to the offline checker.
    return {p.name: sha(p) for p in sorted(root.iterdir())
            if p.is_file() and p.name != "manifest.json"}


def profile(model):
    return load(INPUTS / ("flash.json" if model == "flash" else "qwen4.json"))


def validate(root):
    manifest = load(root / "manifest.json")
    require(manifest["schema"] == 1 and files(root) == manifest["files"], "changed or missing artifacts")
    cfg = manifest["conditions"]
    model, case = cfg["model"], cfg["case"]
    require(cfg["protocol"] == protocol(), "harness changed; use the recorded version")
    identity = manifest["identity"]
    require(re.fullmatch("[a-f0-9]{40}", identity["revision"]) and
            re.fullmatch("sha256:[a-f0-9]{64}", identity["image"]) and
            re.fullmatch("[a-f0-9]{64}", identity["executable"]), "missing build provenance")
    require(cfg["weights"] and all(re.fullmatch("[0-9a-f]{64}", x) for x in cfg["weights"]),
            "weight hashes required")
    if model == "flash" and case == "ar":
        require(re.fullmatch("[a-f0-9]{64}", identity["gdn_test"]), "missing GDN test binary hash")
        check_gdn((root / "gdn.log").read_text(errors="replace"))
    prompts = load(root / "prompts.json")
    if case == "distinct":
        require(prompts[0] == profile(model) and len(prompts) == 8 and
                len({p["messages"][0]["content"] for p in prompts}) == 8, "distinct prompts")
    else:
        require(prompts == ([] if case in ("split", "cache") else [profile(model)]), "input changed")
    records, prefixes, stats = {}, [], Counter()
    offsets = load(root / "offsets.json")
    times = load(root / "wall-ms.json")
    for stage in stages(model, case):
        raw_log = (root / f"{stage.name}.log").read_bytes()
        log = raw_log.decode(errors="replace")
        require(("QREG A " in log) == cfg["diagnostic"], "diagnostic build/flag mismatch")
        expected = command(stage, case, *manifest["paths"])
        require(load(root / f"{stage.name}.json") == expected, f"{stage.name}: launch args changed")
        require("device_arch=gfx1151" in log and
                re.search(r"event=load_completed .*sessions=" + str(stage.width) +
                          r" context_tokens=4096 speculative=" + stage.mode + r"\b", log),
                f"{stage.name}: actual mode, GPU, sessions or context unconfirmed")
        if case in ("split", "cache"):
            evidence(log, stage)
        end = 0
        for group in stage.groups:
            begin, finish = offsets[group[0]]
            require(end <= begin <= finish <= len(raw_log), "invalid log offsets")
            end = finish
            require(math.isfinite(times[group[0]]) and times[group[0]] > 0, "invalid wave duration")
            for key in group:
                body = request(case, key, prompts, records.get("cold", {}).get("text"))
                require(load(root / f"{key}.request.json") == body, f"{key}: request changed")
                data = (root / f"{key}.response").read_bytes()
                try:
                    if case in ("split", "cache"):
                        row = raw(data, key)
                    else:
                        row = chat(data, 2040 if model == "flash" else 2039,
                                   body["max_tokens"], stage.width, stage.mode)
                except (ValueError, KeyError, IndexError, TypeError) as e:
                    raise ValueError(f"{key}: {e}") from e
                require(all(math.isfinite(x) and x >= 0 for x in row["timing"].values()),
                        f"{key}: invalid timing")
                if body["max_tokens"] == 128:
                    records[key] = row
            if group[0] in records:
                records[group[0]]["timing"]["wall_ms"] = times[group[0]]
                if cfg["diagnostic"]:
                    attach(group, records, raw_log[begin:finish].decode(errors="replace"),
                           model, case, prefixes, stats)
    if cfg["diagnostic"]:
        if case in ("mtp", "distinct") and model != "flash":
            require(stats["peak"] > 8, "no observed verification batch over 8 rows")
        manifest["diagnostics"] = dict(peak_rows=stats["peak"], expert_slots=stats["slots"],
                                       repeated_slots=stats["repeated"])
    return manifest, records


def within(case, records):
    issues = []
    for key, row in records.items():
        ref = reference_key(case, key)
        delta = difference(records[ref], row)
        if delta:
            issues.append(f"{key} vs {ref}: {delta}")
        if row.get("gdn") and key.split("-")[-1] != "0":
            peer = records[key.rsplit("-", 1)[0] + "-0"]
            if row["gdn"] != peer["gdn"]:
                pos = next(i for i in sorted(row["gdn"]) if row["gdn"][i] != peer["gdn"].get(i))
                issues.append(f"{key}: GDN layer 12 position {pos} differs within wave")
    return issues


def compare(a, b):
    """No tolerance for output or score drift. Timings never cancel out failures."""
    left, right = a[0], b[0]
    require(left["conditions"] == right["conditions"], "different workload, environment or weights")
    require(left["files"]["prompts.json"] == right["files"]["prompts.json"], "different fitted prompts")
    require(a[1].keys() == b[1].keys(), "different request sets")
    failures, changes, slower = [], [], []
    for key, x in a[1].items():
        y = b[1][key]
        delta = difference(x, y)
        if delta:
            failures.append(f"{key}: {delta}")
        for field in ("scores", "top", "logits"):
            if x.get(field) != y.get(field):
                failures.append(f"{key}: {field} #{first(x[field], y[field])}")
        for field in ("prefix", "gdn"):
            if x.get(field) != y.get(field):
                failures.append(f"{key}: {field}")
        for field in ("accepted", "rounds", "proposed", "blocks", "experts"):
            if x.get(field) != y.get(field):
                if field in ("blocks", "experts"):
                    changes.append(f"{key}: {field} changed")
                else:
                    changes.append(f"{key}: {field} {x[field]} -> {y[field]}")
        if left["conditions"]["diagnostic"]:
            continue
        for phase, old in x["timing"].items():
            new = y["timing"][phase]
            if new - old >= 10 and new >= old * 1.05:
                slower.append(dict(request=key, phase=phase, before=old, after=new))
    return dict(differences=failures, draft_changes=changes, timing_flags=slower)


def review(*roots):
    require(len(roots) in (1, 2), "give one run, or baseline and candidate")
    if len(roots) == 2:
        require(not roots[0].samefile(roots[1]), "same capture supplied twice")
    results = [validate(root) for root in roots]
    report = {"runs": []}
    for root, (manifest, records) in zip(roots, results):
        cfg = manifest["conditions"]
        issues = within(cfg["case"], records)
        report["runs"].append(dict(directory=str(root), model=cfg["model"], case=cfg["case"],
                                   identity=manifest["identity"], requests=len(records),
                                   diagnostics=manifest.get("diagnostics"), mismatches=issues))
    if len(results) == 2:
        report.update(compare(*results))
    report["output_match"] = not (any(r["mismatches"] for r in report["runs"]) or
                                  report.get("differences"))
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runs", nargs="+", type=Path)
    args = parser.parse_args()
    try:
        report = review(*args.runs)
    except (ValueError, OSError, KeyError, TypeError, IndexError) as exc:
        print(f"INCOMPLETE: {exc}", file=sys.stderr)
        return 2
    print(json.dumps(report, ensure_ascii=False, indent=2))
    if not report["output_match"]:
        return 1
    return 3 if report.get("draft_changes") or report.get("timing_flags") else 0


if __name__ == "__main__":
    sys.exit(main())

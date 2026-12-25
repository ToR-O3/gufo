"""Parse only the isolated diagnostic build. Never infer token IDs from text."""
from collections import Counter, defaultdict
import re

from cases import require


def parse_wave(lines, size, start):
    lanes = defaultdict(lambda: dict(ids=[], logits=[], blocks=[], gdn={}, experts={}))
    routes = []
    counts = Counter()
    for line in lines.splitlines():
        if not line.startswith("QREG "):
            continue
        _, kind, sid, pos, *fields = line.split()
        pos = int(pos)
        lane = lanes[sid]
        if kind == "G":
            bits, digest = fields
            require(pos in (2135, 2136) and pos not in lane["gdn"], "bad GDN position")
            require(re.fullmatch("[0-9a-f]{64}", digest), "bad GDN digest")
            lane["gdn"][pos] = [bits, digest]
        elif kind == "E":
            layer, width, *ids = map(int, fields)
            require(width > 8 and ids and min(ids) >= 0, "unexpected routed IDs")
            lane["experts"].setdefault((pos, layer), []).append(ids)
            routes.extend(ids)
            counts["rows"] += 1
            if not counts["remaining"]:
                counts["remaining"] = width
                counts["max_rows"] = max(counts["max_rows"], width)
            counts["remaining"] -= 1
            if not counts["remaining"]:
                counts["slots"] += len(routes)
                counts["repeated"] += len(routes) - len(set(routes))
                routes.clear()
        else:
            token, bits, digest, value = fields
            require(kind in ("A", "V") and int(token) >= 0 and
                    re.fullmatch("[0-9a-f]{8}", bits) and re.fullmatch("[0-9a-f]{64}", digest),
                    "invalid token trace")
            if kind == "A":
                require(re.fullmatch("[0-9a-f]{64}", value), "invalid prefix")
                lane.setdefault("prefix", value)
                lane["blocks"].append([])
            else:
                block = lane["blocks"][-1]
                require(value in ("0", "1") and (not block or block[-1][1] or value == "0"),
                        "accepted past rejected draft")
                block.append([int(token), int(value), bits, digest])
                if value == "0":
                    continue
            require(pos == start + len(lane["ids"]), f"non-contiguous target at {pos}")
            lane["ids"].append(int(token))
            lane["logits"].append([bits, digest])
    require(not routes and len(lanes) == size and all(len(l["ids"]) == 128 for l in lanes.values()),
            "incomplete diagnostic wave")
    # Worker arrival order and pointer values are not stable identifiers.
    return sorted(lanes.values(), key=lambda l: (l["prefix"], l["ids"], l["logits"])), counts


def attach(group, rows, lines, model, case, references, totals):
    start = rows[group[0]]["prefill"] + rows[group[0]]["cached"]
    lanes, counts = parse_wave(lines, len(group), start)
    totals.update(counts)
    totals["peak"] = max(totals["peak"], counts["max_rows"])
    if case == "distinct":
        if group[0].startswith("solo-"):
            references.append(lanes[0]["prefix"])
            require(len(set(references)) == len(references), "duplicate prefix")
        else:
            require(sorted(references[:len(group)]) == [l["prefix"] for l in lanes], "wrong prefixes")
            lanes.sort(key=lambda lane: references.index(lane["prefix"]))
    else:
        require(len({l["prefix"] for l in lanes}) == 1, "unexpected prefix differences")
    for key, lane in zip(group, lanes):
        if case == "ar" and model != "flash" and len(group) > 1:
            require(set(lane["gdn"]) == {2135, 2136}, f"{key}: missing GDN probes")
        rows[key].update(lane)

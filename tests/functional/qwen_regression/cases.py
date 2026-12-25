"""Pinned workloads shared by capture and offline verification. No server imports."""
import json
import re
from dataclasses import dataclass
from pathlib import Path

INPUTS = Path(__file__).with_name("inputs")
CASES = {
    "orca": ("split", "cache", "ar", "mtp", "mtp2", "distinct"),
    "unsloth": ("split", "cache", "ar", "mtp", "distinct"),
    "flash": ("ar", "mtp", "dflash2"),
}
FOLLOW = "\n\nFor each of those claims provide an example.\n"


def require(ok, message):
    if not ok:
        raise ValueError(message)


def load(path):
    return json.loads(path.read_bytes())


def save(path, obj):
    with path.open("x", encoding="utf-8") as f:
        json.dump(obj, f, ensure_ascii=False, indent=2, allow_nan=False)
        f.write("\n")


@dataclass(frozen=True)
class Stage:
    name: str
    mode: str
    width: int
    groups: tuple  # Each tuple in groups is a simultaneous wave of requests.


def stages(model, case):
    require(case in CASES[model], f"unsupported model/case: {model}/{case}")
    if case == "split":  # Orca 512 + 1536, first difference at token 50.
        yield Stage("ar", "off", 8, (("solo",), tuple(f"c8-0-{i}" for i in range(8))))
    elif case == "cache":  # v0.43 Unsloth, continuation token 42.
        yield Stage("warm", "off", 2, (("cold",), ("ram",), ("ram-follow",)))
        yield Stage("restart", "off", 2, (("disk",), ("fresh",), ("disk-input",)))
    else:
        # Preserve identical prompt histories, including the one-token warmups.
        count = 8 if case == "distinct" else 1
        yield Stage("control", "off", 1, tuple(
            (f"solo-{n}-{i}",) for i in range(count) for n in ("warm", "ref")))
        mode = {"ar": "off", "dflash2": "dflash2"}.get(case, "mtp")
        if case == "ar":
            widths = [{"orca": 6, "unsloth": 2, "flash": 8}[model]]
        elif case == "mtp2":
            widths = [2]
        elif model == "flash":
            widths = [1, 8]
        else:
            widths = [4, 6, 8]  # v0.41 Orca, 12 + 18 + 24 responses.
        for width in widths:
            # v0.42 GDN: four independent starts, three measured waves each.
            for restart in range(4 if case == "ar" and model != "flash" else 1):
                name = f"{mode}-c{width}-s{restart}"
                yield Stage(name, mode, width, tuple(
                    tuple(f"{name}-{r}-{i}" for i in range(width))
                    for r in ("warm", "1", "2", "3")))


def request(case, key, prompts, cold=None):
    if case in ("split", "cache"):
        text = (INPUTS / f"{case}.txt").read_text()
        if key in ("ram-follow", "disk", "fresh"):
            text += cold + FOLLOW
        return dict(model="bench", prompt=text, max_tokens=128, temperature=0,
                    seed=19, presence_penalty=1.5, ignore_eos=True, logprobs=1,
                    cache_prompt=key in ("ram", "ram-follow", "disk", "disk-input"),
                    cache_persist=key == "cold")
    i = int(key.rsplit("-", 1)[1]) if case == "distinct" else 0
    return dict(prompts[i], max_tokens=1 if "-warm-" in key else 128)


def first(a, b):
    """One-based position, including strict-prefix differences."""
    return next((i for i, (x, y) in enumerate(zip(a, b), 1) if x != y),
                min(len(a), len(b)) + 1 if len(a) != len(b) else None)


def difference(a, b):
    for field, unit in (("ids", "token ID"), ("pieces", "token piece"), ("text", "character")):
        if a.get(field) != b.get(field):
            return f"{unit} #{first(a[field], b[field])}"
    return None


def chat(data, prompt, n, width, mode):
    # SSE chunks are not token boundaries. Never derive IDs by re-tokenizing.
    lines = [s[5:].strip() for s in data.decode().splitlines() if s.startswith("data:")]
    require(lines and lines[-1] == "[DONE]", "truncated SSE")
    chunks = [json.loads(s) for s in lines[:-1]]
    choices = [c for chunk in chunks for c in chunk["choices"]]
    require(choices and choices[-1]["finish_reason"] == "length", "unexpected stop")
    require(all(set(c["delta"]) <= {"role", "content"} and c["index"] == 0 for c in choices),
            "unexpected reasoning, tool or choice")
    text = "".join(c["delta"].get("content") or "" for c in choices)
    u = chunks[-1]["usage"]
    g = u["gufo"]
    require(text and u["prompt_tokens"] == prompt and u["completion_tokens"] == n,
            "unexpected prompt/output length")
    if n == 128:
        require(u["cached_tokens"] == prompt and g["prefill_tokens"] == 0 and g["cache_hit"],
                "full prefix was not restored")
        require(g["physical_execution_width"] == width, f"expected physical width {width}")
        require(0 <= u["draft_tokens_accepted"] <= u["draft_tokens"] and
                (u["draft_tokens"] > 0) == (mode != "off") == (g["draft_rounds"] > 0),
                "draft count or mode")
    return dict(text=text, cached=u["cached_tokens"], prefill=g["prefill_tokens"],
                width=g["physical_execution_width"], proposed=u["draft_tokens"],
                accepted=u["draft_tokens_accepted"], rounds=g["draft_rounds"],
                timing={k: g[k] for k in ("ttft_ms", "decode_ms", "cache_restore_ms", "prefill_ms")})


CACHE = {
    "cold": (2060, 0, "miss"), "ram": (2060, 2060, "memory"),
    "ram-follow": (2199, 2188, "memory"), "disk": (2199, 2188, "disk"),
    "fresh": (2199, 0, "miss"), "disk-input": (2060, 2060, "disk"),
}


def raw(data, key):
    response = json.loads(data)
    u, t, choice = response["usage"], response["timings"], response["choices"][0]
    prompt, cached, _ = CACHE.get(key, (2048, 0, "miss"))
    logs = choice["logprobs"]
    require(u["prompt_tokens"] == prompt and t["prompt_n"] == prompt - cached and
            u["cached_tokens"] == t["cache_n"] == cached, f"{key}: prefix")
    require(len(logs["tokens"]) == len(logs["token_logprobs"]) == u["completion_tokens"] ==
            t["predicted_n"] == 128 and choice["finish_reason"] == "length" and
            choice["text"] and u["draft_tokens"] == 0, f"{key}: length or mode")
    return dict(text=choice["text"], pieces=logs["tokens"], scores=logs["token_logprobs"],
                top=logs["top_logprobs"], cached=cached, prefill=prompt - cached,
                timing=dict(prefill_ms=t["prompt_ms"], decode_ms=t["predicted_ms"],
                            cache_restore_ms=t["cache_restore_ms"]))


def evidence(log, stage):
    rows = [dict(re.findall(r"(\w+)=(\S+)", line)) for line in log.splitlines()
            if "event=completed" in line and "path=/v1/completions " in line]
    names = [name for group in stage.groups for name in group]
    require(len(rows) == len(names), f"{stage.name}: missing HTTP completions")
    for key, row in zip(names, rows):
        prompt, cached, source = CACHE.get(key, (2048, 0, "miss"))
        require(row["cache"] == source and int(row["cached_tokens"]) == cached and
                int(row["prefill_tokens"]) == prompt - cached and row["status"] == "200",
                f"{key}: expected {source} restore of {cached}")
    if stage.name != "ar":
        return
    require(int(rows[0]["batch_width"]) == 1 and
            max(int(row["batch_width"]) for row in rows[1:]) == 8, "missing physical C8")
    progress = {}
    for rid, n in re.findall(r"\[progress\] request=(\d+) phase=prefill tokens=(\d+)/2048\b", log):
        progress.setdefault(rid, []).append(int(n))
    paths = list(progress.values())
    require(len(paths) == 9 and paths[0] == [2048] and
            all(path[-1] == 2048 for path in paths) and [512, 2048] in paths[1:],
            "no proven 512 + 1536 split")


def command(stage, case, binary, weights, draft, out):
    args = [str(binary), "serve", "--host", "127.0.0.1", "--port", "18078",
            "--sessions", str(stage.width), "llm", "--model", str(weights),
            "--served-model-name", "bench", "--context", "4096",
            "--think", "auto" if case in ("split", "cache") else "off",
            "--speculative", stage.mode, "--seed", "1", "--cache-ram-bytes", "2147483648",
            "--max-pending", "16", "--max-pending-per-client", "16",
            "--request-timeout-ms", "235000", "--log-progress"]
    if draft and stage.mode != "off":
        args.extend(["--mtp-model" if stage.mode == "mtp" else "--dflash-model", str(draft)])
    if case == "cache":
        args.extend(["--cache-disk", str(Path(out) / "disk"), "--cache-disk-bytes", "3221225472"])
    return args


def reference_key(case, key):
    if case == "split":
        return "solo"
    if case == "cache":
        return "fresh" if key in ("ram-follow", "disk", "fresh") else "cold"
    return "solo-ref-" + (key.split("-")[-1] if case == "distinct" else "0")


def check_gdn(log):
    replays = re.findall(r"prepared AR adapter replay=(\d+) all 8 x 128 logits exact; widths=.*?8:([1-9]\d*) ", log)
    require(len(replays) == 2 and len({x for x, _ in replays}) == 2,
            "Flash-Next: missing two exact full-logit C8 replays")

"""Opt-in, paired Qwen4 quality benchmark over the Chat Completions API."""

import argparse
from collections import Counter
import csv
import hashlib
from itertools import combinations
import json
from pathlib import Path
import random
import re
import statistics
import time
from urllib.error import HTTPError
from urllib.parse import urlsplit
from urllib.request import Request, urlopen

from family_smoke import request


AIME_ROWS = ("https://datasets-server.huggingface.co/rows?"
             "dataset=HuggingFaceH4%2Faime_2024&config=default&split=train&offset=0&length=30")
GPQA_SOURCE = "https://huggingface.co/datasets/Idavidrein/gpqa"
SUITES = {
    "aime-2024": (30, 32768, "000–999", r"[0-9]{1,3}"),
    "gpqa-diamond": (198, 16384, "A, B, C, or D", r"[A-D]"),
}
CONDITIONS = {
    "fixed-060": {"thinking_temperature": 0.60, "temperature": 0.60},
    "fixed-090": {"thinking_temperature": 0.90, "temperature": 0.90},
    "fixed-100": {"thinking_temperature": 1.00, "temperature": 1.00},
    "phase-090": {"thinking_temperature": 0.90, "temperature": 0.60},
    "phase-093": {"thinking_temperature": 0.93, "temperature": 0.60},
}
LETTERS = "ABCD"
SAMPLING = {
    "top_p": 0.95, "top_k": 20, "min_p": 0.0,
    "repeat_penalty": 1.0, "presence_penalty": 0.0, "frequency_penalty": 0.0,
    "reasoning_effort": "high", "cache_prompt": False, "cache_persist": False,
}


def save(path, value):
    temporary = path.with_suffix(".tmp")
    temporary.write_text(json.dumps(value, ensure_ascii=False, indent=2) + "\n",
                         encoding="utf-8")
    temporary.replace(path)


def read(path):
    return json.loads(path.read_text(encoding="utf-8"))


def digest(value):
    return hashlib.sha256(json.dumps(value, ensure_ascii=False, sort_keys=True)
                          .encode("utf-8")).hexdigest()


def load_cases(suite, gpqa_csv):
    if suite == "aime-2024":
        rows = [item["row"] for item in request(AIME_ROWS, timeout=30)["rows"]]
        if sorted(row["id"] for row in rows) != list(range(60, 90)):
            raise ValueError("expected the full HuggingFaceH4/aime_2024 train split (IDs 60–89)")
        cases = [{"question": row["problem"].strip(), "answer": row["answer"],
                  "id": str(row["id"])} for row in sorted(rows, key=lambda row: row["id"])]
        source = AIME_ROWS
    else:
        if gpqa_csv is None:
            raise ValueError("supply the official gpqa_diamond.csv with --gpqa-csv")
        with gpqa_csv.open(encoding="utf-8-sig", newline="") as stream:
            rows = list(csv.DictReader(stream))
        cases = [{"question": row["Question"].strip(), "answer": row["Correct Answer"].strip(),
                  "choices": [row[f"Incorrect Answer {i}"].strip() for i in range(1, 4)],
                  "id": str(index)}
                 for index, row in enumerate(rows, 1)]
        source = GPQA_SOURCE
    validate_cases(suite, cases)
    return {"source": source, "cases": cases}


def validate_cases(suite, cases):
    size, _, _, pattern = SUITES[suite]
    if len(cases) != size or len({case["id"] for case in cases}) != size:
        raise ValueError(f"{suite} requires {size} distinct benchmark items")
    if len({case["question"] for case in cases}) != size:
        raise ValueError(f"{suite} has duplicate questions")
    for case in cases:
        if not case["question"] or not case["answer"]:
            raise ValueError(f"missing question or answer in item {case['id']}")
        if suite == "aime-2024" and not re.fullmatch(pattern, case["answer"]):
            raise ValueError(f"invalid AIME answer field in item {case['id']}")
        if suite == "gpqa-diamond":
            options = [case["answer"], *case["choices"]]
            if len(options) != 4 or len(set(options)) != 4 or not all(options):
                raise ValueError(f"invalid GPQA choices in item {case['id']}")


def problem(suite, case, seed):
    question, expected = case["question"], case["answer"]
    if suite == "gpqa-diamond":
        options = [expected, *case["choices"]]
        random.Random(f"{seed}:{case['id']}").shuffle(options)
        expected = LETTERS[options.index(expected)]
        question += "\n\n" + "\n".join(f"{letter}. {option}"
                                     for letter, option in zip(LETTERS, options))
    else:
        expected = int(expected)
    answer_type = SUITES[suite][2]
    prompt = (f"{question}\n\nSolve the problem and give your final answer as "
              f"\\boxed{{answer}}, where answer is {answer_type}.")
    return prompt, expected


def final_answer(text, suite):
    pattern = SUITES[suite][3]
    cleaned = text.replace(chr(36), "").replace("*", "").strip()
    boxed = re.findall(r"\\boxed\s*\{\s*(?:\\text\s*\{\s*)?(" + pattern +
                       r")\s*\}[\s}]*", cleaned, re.I)
    if boxed:
        answer = boxed[-1]
    else:
        lines = cleaned.splitlines()
        if not lines:
            return None
        line = lines[-1].strip()
        explicit = re.fullmatch(r"(?:(?:the )?(?:final )?answer\s*(?:is\s+|[:=]\s*))?[\s(]*("
                                + pattern + r")[\s).]*", line, re.I)
        if not explicit and suite == "aime-2024":
            explicit = re.fullmatch(r"(?:total|final answer)[:=]\s*[0-9 +*/×÷()-]+=\s*("
                                    + pattern + r")[.]?", line, re.I)
        if not explicit:
            return None
        answer = explicit[1]
    return int(answer) if suite == "aime-2024" else answer.upper()


def repetition(text):
    units = re.findall(r"\w+|[^\w\s]", text.casefold())
    grams = list(zip(*(units[i:] for i in range(8))))
    duplicate_fraction = 1 - len(set(grams)) / len(grams) if grams else 0.0
    # Four adjacent identical motifs, as in the earlier Gufo diagnostic.
    for width in range(8, min(128, len(units) // 4) + 1):
        run = 0
        for i in range(width, len(units)):
            run = run + 1 if units[i] == units[i - width] else 0
            if run >= 3 * width and len(set(units[i - width + 1:i + 1])) >= 3:
                return duplicate_fraction, True
    return duplicate_fraction, False


def score(response, suite, expected, cap, model):
    if response.get("model") != model or len(response.get("choices", [])) != 1:
        raise ValueError("expected one completion from the requested model")
    choice = response["choices"][0]
    usage = response["usage"]
    finish = choice["finish_reason"]
    tokens = usage["completion_tokens"]
    thought_tokens = usage["completion_tokens_details"]["reasoning_tokens"]
    if type(tokens) is not int or type(thought_tokens) is not int or not (
            0 <= thought_tokens <= tokens <= cap):
        raise ValueError("inconsistent completion and reasoning token counts")
    if finish not in ("stop", "length") or (finish == "length" and tokens != cap):
        raise ValueError(f"unexpected termination: {finish} at {tokens}/{cap} tokens")
    message = choice["message"]
    if "tool_calls" in message and message["tool_calls"]:
        raise ValueError("reasoning benchmark unexpectedly returned a tool call")
    thought = message.get("reasoning_content") or ""
    answer = final_answer(message.get("content") or "", suite)
    repeated, loop = repetition(thought)
    outcome = "length" if finish == "length" else (
        "unparsed" if answer is None else "correct" if answer == expected else "wrong")
    return {
        "outcome": outcome, "expected": expected, "extracted": answer,
        "completion_tokens": tokens, "reasoning_tokens": thought_tokens,
        "draft_tokens": usage.get("draft_tokens", 0),
        "draft_tokens_accepted": usage.get("draft_tokens_accepted", 0),
        "lexical_8gram_repeat": repeated,
        "obvious_loop": loop,
    }


def statistics_for(rows):
    counts = Counter(row["outcome"] for row in rows)
    n = len(rows)
    completed = n - counts["length"]
    stalled_repeats = [r["lexical_8gram_repeat"] for r in rows if r["outcome"] == "length"]
    return {
        "attempts": n, "completed": completed, "correct": counts["correct"],
        "wrong": counts["wrong"], "unparsed": counts["unparsed"], "length": counts["length"],
        "accuracy": counts["correct"] / n if n else None,
        "accuracy_on_completed": counts["correct"] / completed if completed else None,
        "mean_completion_tokens": statistics.mean(r["completion_tokens"] for r in rows) if n else None,
        "mean_reasoning_tokens": statistics.mean(r["reasoning_tokens"] for r in rows) if n else None,
        "mean_lexical_8gram_repeat": statistics.mean(r["lexical_8gram_repeat"] for r in rows) if n else None,
        "mean_lexical_8gram_repeat_at_limit": statistics.mean(stalled_repeats) if stalled_repeats else None,
        "obvious_loops": sum(r["obvious_loop"] for r in rows),
        "draft_tokens": sum(r["draft_tokens"] for r in rows),
        "draft_tokens_accepted": sum(r["draft_tokens_accepted"] for r in rows),
    }


def summarize(plan, results):
    size = plan["questions"]
    seeds = plan["seeds"]
    report = {
        "suite": plan["suite"], "dataset_sha256": plan["dataset_sha256"],
        "model": plan["model"], "max_completion_tokens": plan["max_completion_tokens"],
        "complete": len(results) == size * len(seeds) * len(CONDITIONS),
        "attempts": len(results), "planned_attempts": size * len(seeds) * len(CONDITIONS),
        "conditions": {},
    }
    for arm, temperatures in CONDITIONS.items():
        rows = [row for (_, _, name), row in results.items() if name == arm]
        arms = statistics_for(rows)
        arms["thinking_temperature"] = temperatures["thinking_temperature"]
        arms["answer_temperature"] = temperatures["temperature"]
        by_seed = {str(seed): statistics_for([row for (_, s, name), row in results.items()
                                            if s == seed and name == arm])
                   for seed in seeds}
        full_rounds = [100 * item["accuracy"] for item in by_seed.values()
                       if item["attempts"] == size]
        arms["full_seed_score_stdev_pp"] = statistics.stdev(full_rounds) if len(full_rounds) > 1 else None
        arms["by_seed"] = by_seed
        report["conditions"][arm] = arms
    paired = {}
    for left, right in combinations(CONDITIONS, 2):
        counts = Counter()
        for (index, seed, arm), row in results.items():
            if arm != left:
                continue
            other = results.get((index, seed, right))
            if other is not None:
                counts[f"{row['outcome']} -> {other['outcome']}"] += 1
        paired[f"{left} -> {right}"] = dict(sorted(counts.items()))
    report["paired_outcomes"] = paired
    report["valid_for_comparison"] = report["complete"] and all(
        arm["mean_reasoning_tokens"] > 0 for arm in report["conditions"].values())
    return report


def check_server(base_url, plan):
    props = request(base_url + "/props", timeout=10)
    settings = props["default_generation_settings"]
    if props["model_alias"] != plan["model"]:
        raise ValueError(f"server reports {props['model_alias']!r}, expected {plan['model']!r}")
    cap = plan["max_completion_tokens"]
    if settings["n_ctx"] < cap + 2048 or settings["params"]["max_tokens"] < cap:
        raise ValueError(f"server needs context >= {cap + 2048} and max-tokens >= {cap}")
    # The token-count endpoint shares the chat parser without generating text.
    # An older Gufo can ignore the unknown temperature field and return a count.
    probe = {"model": plan["model"], "messages": [{"role": "user", "content": "Test"}],
             "thinking_temperature": 3}
    try:
        # Inspect the JSON error here before family_smoke.request consumes its body.
        check = Request(base_url + "/v1/chat/completions/input_tokens", json.dumps(probe).encode(),
                        {"Content-Type": "application/json"})
        with urlopen(check, timeout=10):
            pass
    except HTTPError as error:
        payload = json.load(error)
        if error.code != 400 or payload.get("error", {}).get("code") != "invalid_thinking_temperature":
            raise ValueError(f"temperature validation returned an unexpected error: {payload}") from error
    else:
        raise ValueError("this server does not validate thinking_temperature; use the candidate build")
    return {key: props[key] for key in ("model_alias", "model_path", "build_info",
                                       "total_slots", "default_generation_settings")}


def run_trials(output, data, plan):
    server = check_server(plan["base_url"], plan)
    server_file = output / "server.json"
    if server_file.exists() and read(server_file) != server:
        raise ValueError("server configuration changed; use a new output directory")
    save(server_file, server)
    trials = output / "trials"
    trials.mkdir(exist_ok=True)
    results = {}
    work = []
    for seed_index, seed in enumerate(plan["seeds"]):
        for index, case in enumerate(data["cases"]):
            prompt, expected = problem(plan["suite"], case, seed)
            arms = list(CONDITIONS)
            offset = (seed_index + index) % len(arms)
            for arm in arms[offset:] + arms[:offset]:
                key = (index, seed, arm)
                file = trials / f"{case['id']}-{seed}-{arm}.json"
                body = {
                    **SAMPLING, **CONDITIONS[arm],
                    "model": plan["model"], "seed": seed,
                    "max_completion_tokens": plan["max_completion_tokens"],
                    "messages": [{"role": "user", "content": prompt}],
                }
                if file.exists():
                    record = read(file)
                    if record["request"] != body or record["score"]["expected"] != expected:
                        raise ValueError(f"saved request does not match this run: {file.name}")
                    results[key] = record["score"]
                else:
                    work.append((file, key, body, expected))

    summary = output / "summary.json"
    try:
        for file, key, body, expected in work:
            started = time.monotonic()
            response = None
            try:
                response = request(plan["base_url"] + "/v1/chat/completions", body, timeout=3600)
                result = score(response, plan["suite"], expected,
                               plan["max_completion_tokens"], plan["model"])
            except Exception as error:
                save(output / "last-error.json",
                     {"trial": file.stem, "error": str(error), "request": body, "response": response})
                raise
            save(file, {"request": body, "response": response, "score": result,
                        "wall_seconds": time.monotonic() - started})
            results[key] = result
            if len(results) % len(CONDITIONS) == 0:
                save(summary, summarize(plan, results))
            print(f"{len(results)}/{plan['attempts']} {file.stem}: {result['outcome']}", flush=True)
    finally:
        save(summary, summarize(plan, results))
    if not read(summary)["valid_for_comparison"]:
        raise ValueError("an entire arm produced no reasoning tokens; verify the thinking mode")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--suite", choices=SUITES, default="aime-2024")
    parser.add_argument("--gpqa-csv", type=Path)
    parser.add_argument("--base-url", required=True, help="loopback URL of the Gufo candidate")
    parser.add_argument("--model", required=True, help="served model alias")
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--seeds", type=int, nargs="+")
    parser.add_argument("--plan-only", action="store_true", help="prepare data and print costs without inference")
    args = parser.parse_args()
    url = urlsplit(args.base_url)
    if (url.scheme != "http" or url.hostname not in ("localhost", "127.0.0.1", "::1")
            or url.username is not None or url.path not in ("", "/") or url.query or url.fragment):
        parser.error("--base-url must be an HTTP loopback origin")
    seeds = args.seeds or ([42, 12345, 2026] if args.suite == "aime-2024" else [42])
    if len(seeds) != len(set(seeds)) or min(seeds) < 0:
        parser.error("--seeds needs distinct nonnegative values")
    if args.gpqa_csv and args.suite != "gpqa-diamond":
        parser.error("--gpqa-csv is only used with --suite gpqa-diamond")
    args.output.mkdir(parents=True, exist_ok=True)
    data_file = args.output / "dataset.json"
    data = read(data_file) if data_file.exists() else load_cases(args.suite, args.gpqa_csv)
    validate_cases(args.suite, data["cases"])
    if args.gpqa_csv and data_file.exists() and data != load_cases(args.suite, args.gpqa_csv):
        parser.error("the supplied GPQA CSV does not match the cached dataset")
    size, cap, _, _ = SUITES[args.suite]
    attempts = size * len(seeds) * len(CONDITIONS)
    plan = {
        "protocol": 2, "suite": args.suite, "dataset_sha256": digest(data),
        "model": args.model, "base_url": args.base_url.rstrip("/"), "seeds": seeds,
        "questions": size, "max_completion_tokens": cap, "attempts": attempts,
        "maximum_generated_tokens": attempts * cap,
        "common_sampling": SAMPLING, "conditions": CONDITIONS,
    }
    plan_file = args.output / "plan.json"
    if plan_file.exists() and read(plan_file) != plan:
        parser.error("existing plan differs; use a separate output directory")
    save(data_file, data)
    save(plan_file, plan)
    print(json.dumps(plan, ensure_ascii=False, indent=2), flush=True)
    if not args.plan_only:
        run_trials(args.output, data, plan)


if __name__ == "__main__":
    main()

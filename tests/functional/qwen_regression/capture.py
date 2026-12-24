"""Explicit live capture inside an isolated GPU container, after UMA is restored."""
import argparse
import concurrent.futures
import contextlib
import json
import os
from pathlib import Path
import re
import socket
import subprocess
import threading
import time
import urllib.request

from cases import CASES, INPUTS, check_gdn, command, load, request, require, save, stages
from compare import files, profile, protocol, review, sha, validate


def http(route, body=None, timeout=260):
    req = urllib.request.Request("http://127.0.0.1:18078/" + route,
                                 json.dumps(body).encode() if body is not None else None,
                                 {"Content-Type": "application/json"})
    # Do not send local model traffic to an environment-configured proxy.
    with urllib.request.build_opener(urllib.request.ProxyHandler({})).open(req, timeout=timeout) as r:
        return r.read()


@contextlib.contextmanager
def server(root, stage, case, paths):
    args = command(stage, case, *paths)
    save(root / f"{stage.name}.json", args)
    log = root / f"{stage.name}.log"
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 18078))
    with log.open("xb") as out:
        proc = subprocess.Popen(args, stdout=out, stderr=subprocess.STDOUT,
                                env=dict(os.environ, HOME=str(root), XDG_CACHE_HOME=str(root / "cache")))
        try:
            deadline = time.monotonic() + 300
            while time.monotonic() < deadline:
                require(proc.poll() is None, f"server exited; see {log}")
                try:
                    if json.loads(http("ready", timeout=2)).get("status") == "ready":
                        break
                except OSError:
                    pass
                time.sleep(0.25)
            else:
                raise TimeoutError(f"startup: {log}")
            print(f"ready {stage.name}", flush=True)
            yield log
            require(proc.poll() is None, f"server exited; see {log}")
        finally:
            if proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(timeout=30)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait()
                    raise


def wait_published(log):
    deadline = time.monotonic() + 60
    while time.monotonic() < deadline:
        seen = re.findall(r"event=published\s+tokens=(\d+)", log.read_text(errors="replace"))
        if {"2060", "2188"}.issubset(seen):
            return
        time.sleep(0.25)
    raise TimeoutError("missing persisted input or completion checkpoint")


def prompts_for(model, case, reference):
    if case in ("cache", "split"):
        return []
    base = profile(model)
    if case != "distinct":
        return [base]
    body, task = base["messages"][0]["content"].rsplit("\n\n", 1)
    texts = [body] + load(INPUTS / "distinct.json")
    frozen = load(reference / "prompts.json") if reference else None
    result = []
    for i, text in enumerate(texts):
        for _ in range(9):
            p = frozen[i] if frozen else dict(
                base, messages=[dict(role="user", content=text + "\n\n" + task)])
            data = json.loads(http("v1/chat/completions/input_tokens", p))
            extra = data["input_tokens"] - 2039
            if not extra:
                result.append(p)
                break
            require(not frozen and i > 0, "pinned prompt length changed")
            if extra > 0:
                text = text.rsplit(" ", extra)[0].rstrip(".") + "."
            else:
                text = text.rstrip(".") + " the" * (-extra) + "."
        else:
            raise ValueError(f"cannot fit request {i}")
    return result


def wave(root, group, case, prompts, cold):
    gate = threading.Barrier(len(group), timeout=30)

    def send(key):
        body = request(case, key, prompts, cold)
        save(root / f"{key}.request.json", body)
        route = "v1/completions" if "prompt" in body else "v1/chat/completions"
        gate.wait()
        start = time.monotonic_ns()
        data = http(route, body)
        end = time.monotonic_ns()
        with (root / f"{key}.response").open("xb") as out:
            out.write(data)
        return start, end

    with concurrent.futures.ThreadPoolExecutor(len(group)) as pool:
        times = list(pool.map(send, group))
    return (max(t[1] for t in times) - min(t[0] for t in times)) / 1e6


def shards(path):
    match = re.search(r"-(\d{5})-of-(\d{5})\.gguf$", path.name)
    if not match:
        return [path]
    require(int(match[1]) == 1 and int(match[2]) >= 1, "supply first GGUF shard")
    return [path.with_name(path.name[:match.start()] + f"-{n:05d}-of-{match[2]}.gguf")
            for n in range(1, int(match[2]) + 1)]


def capture(args):
    root = args.out.absolute()
    model, case = args.model, args.case
    plan = list(stages(model, case))
    flash_ar = model == "flash" and case == "ar"
    require(bool(args.gdn_test) == flash_ar, "--gdn-test is required only for Flash-Next AR")
    require(bool(args.draft) == (model == "flash" and case != "ar"),
            "separate --draft only for Flash-Next MTP or DFlash2")
    require(re.fullmatch("sha256:[a-f0-9]{64}", args.image), "specify immutable image ID")
    require(re.fullmatch("[a-f0-9]{40}", args.revision), "specify full source commit")
    paths = [str(args.binary.absolute()), str(args.weights.absolute()),
             str(args.draft.absolute()) if args.draft else None, str(root)]
    root.mkdir(parents=True)
    weights = shards(args.weights) + (shards(args.draft) if args.draft else [])
    cfg = dict(model=model, case=case, diagnostic=args.diagnostic,
               protocol=protocol(), weights=[sha(p) for p in weights],
               toolchain=args.toolchain,
               environment={k: os.getenv(k) for k in ("HSA_ENABLE_SDMA", "HSA_OVERRIDE_GFX_VERSION",
                                                       "HIP_VISIBLE_DEVICES", "ROCR_VISIBLE_DEVICES",
                                                       "GPU_MAX_ALLOC_PERCENT", "GUFO_EXTENSION_DIRS")})
    identity = dict(image=args.image, revision=args.revision, executable=sha(args.binary))
    if args.reference:
        ref, _ = validate(args.reference)
        require(ref["conditions"] == cfg, "wrong reference conditions")
    if flash_ar:
        identity["gdn_test"] = sha(args.gdn_test)
        log = root / "gdn.log"
        with log.open("xb") as f:
            subprocess.run([str(args.gdn_test.absolute()), "--gdn-ar-c8"], check=True, timeout=1800,
                           env=dict(os.environ, QWEN38_FLASH_NEXT_MODEL=paths[1]),
                           stdout=f, stderr=subprocess.STDOUT)
        check_gdn(log.read_text(errors="replace"))
    if case == "cache":
        (root / "disk").mkdir()
    prompts = cold = None
    times, offsets = {}, {}
    for stage in plan:
        with server(root, stage, case, paths) as log:
            if prompts is None:
                prompts = prompts_for(model, case, args.reference)
                save(root / "prompts.json", prompts)
            for group in stage.groups:
                start = log.stat().st_size
                times[group[0]] = wave(root, group, case, prompts, cold)
                offsets[group[0]] = [start, log.stat().st_size]
                if group == ("cold",):
                    cold = load(root / "cold.response")["choices"][0]["text"]
            if stage.name == "warm":
                wait_published(log)
    save(root / "wall-ms.json", times)
    save(root / "offsets.json", offsets)
    save(root / "manifest.json", dict(schema=1, conditions=cfg, identity=identity,
                                     paths=paths, files=files(root)))
    report = review(args.reference, root) if args.reference else review(root)
    print(json.dumps(report, ensure_ascii=False, indent=2))
    if not report["output_match"]:
        return 1
    return 3 if report.get("draft_changes") or report.get("timing_flags") else 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--model", choices=CASES, required=True)
    parser.add_argument("--case", required=True)
    for name in ("weights", "binary", "out", "draft", "gdn-test", "reference"):
        parser.add_argument("--" + name, type=Path, required=name in ("weights", "binary", "out"))
    for name in ("revision", "image", "toolchain"):
        parser.add_argument("--" + name, required=True)
    parser.add_argument("--diagnostic", action="store_true")
    parser.add_argument("--run-live", action="store_true", required=True)
    raise SystemExit(capture(parser.parse_args()))

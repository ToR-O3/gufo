"""Prepare one exact NemoSand history at the next requested effort in Gufo RAM."""
import argparse
import json
from pathlib import Path
from urllib.request import Request, urlopen


def prepare(history, effort):
    if effort not in ("low", "high", "max"):
        raise ValueError("unknown NemoChonk reasoning effort")
    if not history.get("model") or not history.get("messages"):
        raise ValueError("provide a chat request with the history to prepare")
    if history["messages"][-1]["role"] != "user":
        raise ValueError("end the reusable history at a user turn")
    if history.get("cache_capture") is False:
        raise ValueError("a read-only request cannot prepare a checkpoint")
    request = dict(history)
    request.pop("stream_options", None)
    request.update(reasoning_effort=effort, max_tokens=1, stream=False,
                   cache_prompt=True, cache_capture=True, cache_persist=False)
    return request


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("history", type=Path, help="chat request through the shared user turn")
    parser.add_argument("--effort", required=True, choices=["low", "high", "max"])
    parser.add_argument("--port", type=int, default=18080)
    args = parser.parse_args()
    body = prepare(json.loads(args.history.read_text(encoding="utf-8")), args.effort)
    req = Request(f"http://127.0.0.1:{args.port}/v1/chat/completions",
                  data=json.dumps(body).encode(), headers={"Content-Type": "application/json"})
    with urlopen(req) as response:
        usage = json.load(response)["usage"]
    detail = usage["gufo"]
    print(json.dumps({"effort": args.effort, "cached_tokens": usage["cached_tokens"],
                      "prefill_ms": detail["prefill_ms"],
                      "captures": detail["component_cache"]["captures"]}))


if __name__ == "__main__":
    main()

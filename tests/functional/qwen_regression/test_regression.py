"""CPU-only. No binaries, GPU, network or external archives required."""
from argparse import Namespace
import contextlib
import io
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

import capture
from cases import (CACHE, INPUTS, chat, check_gdn, command, difference, evidence, first,
                   load, request, save, stages)
from compare import compare, profile, review, validate, within
from diagnostic import parse_wave


def stream(width, mode, text="answer", n=128, cached=2039):
    spec = int(mode != "off")
    metrics = dict(physical_execution_width=width, draft_rounds=spec, prefill_tokens=2039 - cached,
                   cache_hit=bool(cached), ttft_ms=20, decode_ms=250, prefill_ms=0, cache_restore_ms=5)
    usage = dict(prompt_tokens=2039, completion_tokens=n, cached_tokens=cached,
                 draft_tokens=spec * 4, draft_tokens_accepted=spec * 3, gufo=metrics)
    events = [dict(choices=[dict(index=0, delta=dict(content=text), finish_reason="length")]),
              dict(choices=[], usage=usage)]
    return ("".join("data: " + json.dumps(x) + "\n\n" for x in events) + "data: [DONE]\n").encode()


class Cases(unittest.TestCase):
    def test_pinned_profiles(self):
        flash = INPUTS.parents[3] / "src/models/qwen38_flash_next/tests/fixtures/gdn-ar-c8.txt"
        self.assertEqual(flash.read_text(), profile("flash")["messages"][0]["content"])
        self.assertEqual(len(load(INPUTS / "distinct.json")), 7)
        self.assertEqual(request("split", "solo", [])["presence_penalty"], 1.5)
        self.assertIn("answer\n\nFor each", request("cache", "disk", [], "answer")["prompt"])

    def test_historical_counts(self):
        def counts(model, case):
            return [sum(len(g) for g in s.groups[1:]) for s in list(stages(model, case))[1:]]
        self.assertEqual(counts("orca", "mtp"), [12, 18, 24])
        self.assertEqual(counts("orca", "ar"), [18] * 4)
        self.assertEqual(counts("unsloth", "ar"), [6] * 4)
        self.assertEqual(counts("flash", "ar"), [24])
        self.assertRaises(ValueError, list, stages("orca", "dflash2"))

    def test_flash_skip_is_not_success(self):
        log = "prepared AR adapter replay={} all 8 x 128 logits exact; widths=1:5 8:59 \n"
        check_gdn(log.format(0) + log.format(1))
        for incomplete in ("", log.format(0), log.format(1) * 2):
            self.assertRaises(ValueError, check_gdn, incomplete)
        self.assertEqual(len(capture.shards(Path("x-00001-of-00004.gguf"))), 4)
        self.assertRaises(ValueError, capture.shards, Path("x-00002-of-00004.gguf"))

    def test_no_inferred_tokens(self):
        row = chat(stream(6, "off"), 2039, 128, 6, "off")
        self.assertNotIn("ids", row)
        self.assertEqual(difference(row, dict(row, text=row["text"] + "X")), "character #7")
        self.assertEqual(first([1, 2], [1]), 2)

    def test_wrong_execution(self):
        for data in [stream(4, "mtp")[:-9], stream(4, "off"), stream(3, "mtp"),
                     stream(4, "mtp", n=127), stream(4, "mtp", cached=2038)]:
            self.assertRaises(ValueError, chat, data, 2039, 128, 4, "mtp")

    def test_orca_token_50(self):
        solo = dict(text=" the" * 128, pieces=[" the"] * 128)
        split = dict(text=solo["text"], pieces=solo["pieces"].copy())
        split["pieces"][49] = "\n"
        self.assertEqual(within("split", {"solo": solo, "c8-0-5": split}),
                         ["c8-0-5 vs solo: token piece #50"])

    def test_split_evidence(self):
        stage = next(stages("orca", "split"))
        full = ("event=completed path=/v1/completions status=200 cache=miss cached_tokens=0 "
                "prefill_tokens=2048 batch_width={}\n")
        rows = full.format(1) + full.format(8) * 8
        progress = "[progress] request={} phase=prefill tokens={}/2048\n"
        no = rows + "".join(progress.format(i, 2048) for i in range(1, 10))
        yes = no.replace(progress.format(3, 2048), progress.format(3, 512) + progress.format(3, 2048))
        evidence(yes, stage)
        self.assertRaises(ValueError, evidence, no, stage)
        self.assertRaises(ValueError, evidence, yes.replace("width=8", "width=1"), stage)

    def test_cache_source_and_continuation(self):
        start, restart = stages("unsloth", "cache")
        records = {}
        for stage in (start, restart):
            log = ""
            for key, in stage.groups:
                total, restored, source = CACHE[key]
                log += (f"event=completed path=/v1/completions status=200 cache={source} "
                        f"cached_tokens={restored} prefill_tokens={total-restored}\n")
                records[key] = dict(text="abc", pieces=["x"] * 128)
            evidence(log, stage)
        self.assertRaises(ValueError, evidence, log.replace("disk", "memory"), restart)
        for key in ("ram-follow", "disk"):
            records[key]["pieces"][41] = "y"
        self.assertEqual(len(within("cache", records)), 2)
        self.assertIn("#42", within("cache", records)[0])

    def test_trace_accept_reject_and_bit_change(self):
        h = "a" * 64
        def trace(k, i, t, v):
            return f"QREG {k} 0x3 {2039+i} {t} 00000000 {h} {v}\n"
        lines = trace("A", 0, 5, h) + trace("V", 1, 9, 1) + trace("V", 2, 7, 0)
        lines += "".join(trace("A", i, 4, h) for i in range(2, 128))
        lines += f"QREG G 0x3 2135 00000000 {h}\n"
        lines += "".join(f"QREG E 0x3 {2039+i} 12 9 1 {i+2}\n" for i in range(9))
        lane, counts = parse_wave(lines, 1, 2039)
        self.assertEqual(lane[0]["ids"][:3], [5, 9, 4])
        self.assertEqual((counts["max_rows"], counts["repeated"]), (9, 8))
        self.assertRaises(ValueError, parse_wave, lines, 2, 2039)
        self.assertRaises(ValueError, parse_wave, lines.replace(" 2041 4 ", " 2042 4 "), 1, 2039)
        y = dict(lane[0], logits=lane[0]["logits"].copy())
        y["logits"][108] = ["00000001", h]
        m = dict(conditions=dict(diagnostic=True), files={"prompts.json": "same"})
        changed = compare((m, {"r": lane[0]}), (m, {"r": y}))
        self.assertEqual(changed["differences"], ["r: logits #109"])

    def test_gdn_state_precedes_divergence(self):
        info = load(INPUTS.parents[3] / "docs/internal/reviews/v0420/gdn-ar-check.json")
        trace = info["separate_instrumented_run"]
        fault = trace["first_differences"][0]
        self.assertEqual((fault["pos"], fault["layer"], fault["element"]), (2135, 12, 445308))
        self.assertEqual(trace["output_difference"]["pos"], 109)
        rows = {"solo-ref-0": dict(text="same")}
        for i in range(6):
            value = fault["row5_value" if i == 5 else "row0_value"]
            rows[f"off-c6-s0-1-{i}"] = dict(text="same", gdn={2135: value})
        self.assertEqual(within("ar", rows),
                         ["off-c6-s0-1-5: GDN layer 12 position 2135 differs within wave"])

    def test_distinct_mapping(self):
        rows = {"solo-ref-0": dict(text="x"), "solo-ref-1": dict(text="y"),
                "mtp-c4-s0-2-0": dict(text="x"), "mtp-c4-s0-2-1": dict(text="y")}
        self.assertFalse(within("distinct", rows))
        rows["mtp-c4-s0-2-1"] = rows["solo-ref-0"]
        self.assertEqual(len(within("distinct", rows)), 1)

    def test_offline_roundtrip(self):
        # Exercise the actual packer and comparison. No server, sockets or executables.
        @contextlib.contextmanager
        def fake_server(root, stage, case, paths):
            self.stage = stage
            save(root / f"{stage.name}.json", command(stage, case, *paths))
            log = root / f"{stage.name}.log"
            log.write_text(f"device_arch=gfx1151\nevent=load_completed sessions={stage.width} "
                           f"context_tokens=4096 speculative={stage.mode}\n")
            yield log

        def fake_http(route, body):
            self.assertEqual(route, "v1/chat/completions")
            return stream(self.stage.width, self.stage.mode, self.reply, body["max_tokens"])

        with TemporaryDirectory() as temp, patch.object(capture, "server", fake_server), \
                patch.object(capture, "http", fake_http), contextlib.redirect_stdout(io.StringIO()):
            root = Path(temp)
            args = Namespace(binary=Path(__file__), weights=INPUTS / "split.txt", draft=None,
                             gdn_test=None, revision="1" * 40, image="sha256:" + "a" * 64,
                             toolchain="test", model="orca", case="mtp2", out=root / "base",
                             reference=None, diagnostic=False)
            self.reply = "a"
            self.assertEqual(capture.capture(args), 0)
            self.assertRaises(FileExistsError, capture.capture, args)
            args.reference, args.out = args.out, root / "candidate"
            self.assertEqual(capture.capture(args), 0)
            self.assertTrue(review(args.reference, args.out)["output_match"])
            self.assertRaises(ValueError, review, args.reference, args.reference)
            self.reply = "b"  # All candidate answers agree, including solo. Still fail.
            args.out = root / "different"
            self.assertEqual(capture.capture(args), 1)
            a, b = validate(args.reference), validate(args.out)
            b[1]["solo-ref-0"]["timing"]["decode_ms"] = 285
            self.assertEqual(len(compare(a, b)["timing_flags"]), 1)
            b[0]["conditions"]["weights"] = ["0" * 64]
            self.assertRaises(ValueError, compare, a, b)
            (args.out / "solo-ref-0.response").write_bytes(b"incomplete")
            self.assertRaises(ValueError, validate, args.out)
            self.assertRaises(FileNotFoundError, validate, root / "not-captured")


if __name__ == "__main__":
    unittest.main()

#include "nemosand/batch.hpp"

#include <array>
#include <cassert>
#include <iostream>
#include <string_view>

#include "nemosand/metrics.hpp"
#include "nemosand/temperature.hpp"

using namespace nemosand;
using gufo::models::nemochonk::sand::TemperatureCursor;

namespace {
// Deliberately tiny vocabularies. Test the real window, phase and gather logic
// independently of the GGUF parser and the learned vocabularies.
struct Alphabet {
  unsigned VocabSize() const { return 2000; }
  bool IsSpecial(unsigned id) const { return id == 1500; }
  std::string_view TokenBytes(unsigned id) const {
    return id == 1000 ? "a" : "b";
  }
  std::optional<Ids> Tail(std::string_view text) const {
    Ids ids{2, 2, 2, 2};
    for (std::size_t i = 0; i < std::min(text.size(), ids.size()); ++i)
      ids[i] = text[text.size() - 1 - i] == 'a' ? 3 : 4;
    return ids;
  }
};
}  // namespace

int main() {
  // Two sessions share a table but have separate pending proposals. The
  // chosen sibling is physical row 3 in both tree geometries.
  for (std::size_t keep : {2, 3}) {
    GateReport report;
    std::vector<GateEvent> a, b;
    report.Record(a, {Region::Answer, true, true}, false);
    for (int i = 0; i < 4; ++i) {
      report.Record(
          a, {i == 3 ? Region::Answer : Region::Thinking, true, i != 1}, true);
      report.Record(b, {Region::Input, i != 0, i == 2}, true);
    }
    report.Accept(b, 2);
    report.Accept(a, keep, true);
    assert(a.empty() && b.empty());
    assert(report.direct[2].fired == 1 && report.proposed[0].fired == 1);
    assert(report.kept[0].selected == 1 && report.kept[0].fired == 0);
    assert(report.kept[1].selected == keep - 1 && report.kept[1].fired == 1);
    assert(report.kept[2].selected == 1 && report.kept[2].fired == 1);
    // A new, all-masked batch cannot inherit the previous firing.
    report.Record(a, {Region::Answer, false, false}, true);
    report.Accept(a, 1);
    assert(report.kept[2].selected == 1 && report.kept[2].fired == 1);
  }
  std::cout << "PASS gate statistics: rejected prefix tails, alternate "
               "branches, two lanes, masked reuse\n";
  Alphabet tok;
  Buckets buckets{{7, 2, 13, 3}, {}, {}};
  std::vector<std::uint8_t> table(24 * 5 * kStride);
  for (std::size_t c = 0; c < 24; ++c) {
    buckets.offset[c] = 5 * c;
    buckets.size[c] = 5;
  }
  for (std::size_t i = 0; i < 120; ++i) {
    table[i * kStride + 1] = 0x3c;
    table[i * kStride + 2] = static_cast<std::uint8_t>(i);
  }
  buckets.Validate(120);
  RowCache cache(table, 12);
  Settings s;
  s.common = {0.8f, 0.05f};
  s.answer = {0.7f, 0.02f};
  s.thinking = {0.0f, 0.1f};
  const std::array<std::int32_t, 9> seq{4,  34,   1000, 35,  1001,
                                        34, 1000, 35,   1000};
  Regions state;
  state.Extend(seq);
  Batch batch;
  RowStats totals[2];
  for (bool toggle : {false, true}) {
    for (int mode = 0; mode < 3; ++mode) {
      TemperatureCursor cursor{9, 0.60f, toggle ? 0.93f : 0.60f, 999, false};
      s.phase = mode == 2;
      const auto before = cache.hits + cache.misses;
      const auto prior_hits = cache.hits;
      const auto prior_total_hits = totals[toggle].hits;
      const auto prior_rows = totals[toggle].rows;
      for (std::size_t i = 0; i < seq.size(); ++i) {
        const auto id = seq[i];
        const bool inside = i == 2 || i == 3 || i == 6 || i == 7;
        assert(cursor.temperature() == (toggle && inside ? 0.93f : 0.6f));
        if (mode) {
          const auto start = cache.hits;
          const auto used = batch.Prepare(s, tok, tok, buckets, cache, state,
                                          seq, 0, i, 1, 0, true);
          totals[toggle].Add(used, cache.hits - start);
          const float expect = id < 1000   ? 0
                               : mode == 1 ? 0.8f
                               : inside    ? 0
                                           : 0.7f;
          assert(batch.alpha[0] == expect);
        }
        cursor.Accept(id, "x");
      }
      const auto read = cache.hits + cache.misses - before;
      assert(totals[toggle].rows - prior_rows == read);
      assert(totals[toggle].hits - prior_total_hits == cache.hits - prior_hits);
      assert(read == (mode == 0 ? 0u : mode == 1 ? 96u : 48u));
    }
  }
  assert(totals[0].rows == 144 && totals[1].rows == 144);
  assert(totals[0].hits + totals[1].hits == cache.hits);
  assert(288 - cache.hits == cache.misses);
  // Cancel after evaluating a speculative thought. Reuse the same slot
  // with an equal-length answer and compare against a cold session.
  const std::array<std::int32_t, 4> abandoned{4, 1000, 34, 1001};
  const std::array<std::int32_t, 4> retry{4, 1000, 1001, 1001};
  state.Rewind(0);
  state.Extend(abandoned);
  assert(batch.Prepare(s, tok, tok, buckets, cache, state, abandoned, 2, 0, 2,
                       0, false) == 0);
  state.Rewind(2);
  state.Extend(retry);
  Regions cold;
  cold.Extend(retry);
  Batch other;
  assert(batch.Prepare(s, tok, tok, buckets, cache, state, retry, 2, 0, 2, 0,
                       false) == 2);
  assert(other.Prepare(s, tok, tok, buckets, cache, cold, retry, 2, 0, 2, 0,
                       false) == 2);
  assert(batch.alpha == other.alpha && batch.tau == other.tau &&
         batch.input == other.input);
  // Three tree shapes with a deleted thought opener on an alternate path.
  const std::array<std::int32_t, 5> tree{4, 1000, 34, 1001, 1000};
  state.Rewind(0);
  state.Extend(tree);
  batch.Prepare(s, tok, tok, buckets, cache, state, tree, 1, 0, 4, 1, false);
  assert(batch.alpha[3] == 0.7f);
  assert(batch.input[3 * Batch::kInput] == ((3 * 7) ^ (3 * 2)) % 5);
  for (int shape : {0, 2}) {
    batch.Prepare(s, tok, tok, buckets, cache, state, tree, 1, 0, 4, shape,
                  false);
    assert(batch.alpha[3] == 0);
  }
  // Alternating sequences include an image sentinel and a fresh thought.
  // Compare 512+5, irregular chunks and one row at a time.
  std::vector<std::int32_t> text(517, 1000);
  text[0] = 4;
  text[300] = 1500;
  text[510] = 34;
  text[513] = 35;
  text[516] = 1001;
  const auto run = [&](std::size_t width) {
    std::vector<float> trace;
    Regions region;
    for (std::size_t pos = 0; pos < text.size(); pos += width) {
      const auto n = std::min(width, text.size() - pos);
      auto known = std::span(text).first(pos + n);
      region.Extend(known);
      for (std::size_t first = 0; first < n; first += Batch::kBatch) {
        auto size = std::min(Batch::kBatch, n - first);
        batch.Prepare(s, tok, tok, buckets, cache, region, known, pos, first,
                      size, 0, true);
        for (std::size_t r = 0; r < size; ++r) {
          trace.push_back(batch.alpha[r]);
          trace.push_back(batch.tau[r]);
          for (std::size_t c = 0; c < 24; ++c)
            trace.push_back(batch.input[r * Batch::kInput + c * kWidth]);
        }
      }
    }
    return trace;
  };
  const auto trace = run(512);
  assert(run(1) == trace && run(137) == trace && run(517) == trace);
  assert(trace[26 * 300] == 0 && trace[26 * 512] == 0 &&
         trace[26 * 514] == 0.7f);
  assert(trace[26 * 301 + 2] == ((3 * 7) ^ (2 * 2)) % 5);
  std::cout
      << "PASS synthetic controls x6, trees x3, 517 positions x4 splits\n";
}

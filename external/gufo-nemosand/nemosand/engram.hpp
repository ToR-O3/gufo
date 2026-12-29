#pragma once

#include <array>
#include <memory>

#include "nemosand/assets.hpp"
#include "nemosand/batch.hpp"
#include "nemosand/metrics.hpp"
#include "nemosand/projection.hpp"
#include "text/nemochonk_tokenizer.hpp"

namespace nemosand {

// The runner serializes engine access. Each pass completes the injection
// before yielding. Never retain lane histories or a caller's device spans.
struct Engram {
  Assets assets;
  std::shared_ptr<const ::nemochonk::text::Tokenizer> tok;
  Projection projection;
  Batch batch;
  GateReport* report{};  // null on the serving path

  Engram(const std::string& path,
         std::shared_ptr<const ::nemochonk::text::Tokenizer> tokenizer,
         float eps)
      : assets(path),
        tok(std::move(tokenizer)),
        projection(assets.settings.adapter_dir, eps) {
    if (!tok || tok->FindSpecial("[THINK]") != 34 ||
        tok->FindSpecial("[/THINK]") != 35)
      throw std::invalid_argument("NemoSand: incompatible control tokens");
  }

  void Inject(hipStream_t stream, float* streams, Regions& regions,
              RowStats& stats, std::vector<GateEvent>& pending, bool verify,
              std::span<const std::int32_t> history, std::size_t start,
              std::size_t count, int tree, bool prompt,
              const auto& check_cancelled, const auto& refresh,
              const std::function<void()>& overlap = {}) {
    if (assets.settings.prefill_only && !prompt) {
      if (overlap)
        overlap();
      return;
    }
    if (history.size() != start + count)
      throw std::logic_error("NemoSand: missing session token history");
    if (report && verify)
      pending.clear();
    regions.Rewind(start);
    regions.Extend(history);
    for (std::size_t first = 0; first < count; first += Batch::kBatch) {
      check_cancelled();
      const auto n = std::min(count - first, Batch::kBatch);
      const auto hits = assets.cache->hits;
      const auto used =
          batch.Prepare(assets.settings, *tok, *assets.vocab, assets.buckets,
                        *assets.cache, regions, history, start, first, n, tree,
                        prompt, first ? nullptr : overlap);
      stats.Add(used, assets.cache->hits - hits);
      std::array<float, Batch::kBatch> amounts;
      if (used) {
        check_cancelled();
        const float* applied = projection.Inject(
            stream, streams + first * 3 * 3072, batch.input, batch.alpha,
            batch.tau, report ? amounts.data() : nullptr);
        // The next chunk overwrites this mask on the same stream.
        refresh(static_cast<int>(first), static_cast<int>(n), applied);
      }
      if (report) {
        for (std::size_t i = 0; i < n; ++i) {
          const auto region = regions.Before(Prefix(start, first + i, tree));
          const bool active = batch.alpha[i] > 0;
          report->Record(pending, {region, active, active && amounts[i] > 0},
                         verify);
        }
      }
    }
  }
};

}  // namespace nemosand

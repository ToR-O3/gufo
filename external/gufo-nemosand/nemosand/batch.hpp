#pragma once

#include <algorithm>
#include <cstdint>
#include <span>
#include <vector>

#include "nemosand/rows.hpp"

namespace nemosand {

struct Batch {
  static constexpr std::size_t kBatch = 256;
  static constexpr std::size_t kInput = 24 * kWidth;
  std::vector<float> input, alpha, tau;

  std::vector<RowCache::Request> reads;

  // One lane. 'start' is the beginning of the whole pass, even when
  // staging a later group. History may already contain future positions.
  template<class Tokens, class Vocabulary>
  std::size_t Prepare(const Settings& settings, const Tokens& tok,
                      const Vocabulary& vocab, const Buckets& buckets,
                      RowCache& cache, const Regions& regions,
                      std::span<const std::int32_t> history, std::size_t start,
                      std::size_t first, std::size_t count, int tree,
                      bool prompt, const std::function<void()>& overlap = {}) {
    if (!count || count > kBatch || start > history.size() ||
        first > history.size() - start ||
        count > history.size() - start - first)
      throw std::logic_error("NemoSand: invalid input rows");
    input.assign(count * kInput, 0);
    alpha.assign(count, 0);
    tau.assign(count, 0);
    reads.clear();
    std::size_t enabled = 0;
    for (std::size_t i = 0; i < count; ++i) {
      const auto row = first + i;
      const auto prefix = Prefix(start, row, tree);
      const auto strength = settings.At(regions.Before(prefix), prompt);
      if (strength.alpha == 0)
        continue;
      const auto bytes = Window(history, prefix, history[start + row], tok);
      if (!CompleteEnd(bytes))
        continue;
      const auto ids = vocab.Tail(bytes);
      if (!ids)
        continue;
      const auto rows = buckets.Select(*ids, settings.shuffle_seed);
      for (std::size_t c = 0; c < rows.size(); ++c) {
        reads.push_back({rows[c], input.data() + i * kInput + c * kWidth});
      }
      alpha[i] = strength.alpha;
      tau[i] = strength.tau;
      ++enabled;
    }
    cache.Gather(reads, overlap);
    return enabled;
  }
};

}  // namespace nemosand

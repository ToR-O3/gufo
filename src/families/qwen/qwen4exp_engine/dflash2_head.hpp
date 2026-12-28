#pragma once

#include <cstddef>
#include <cstdint>
#include <gufo/ext/gguf_reader.hpp>

#include "src/families/qwen/qwen4exp_engine/dflash2_policy.hpp"
#include "src/families/qwen/qwen4exp_model/config.hpp"

namespace gufo::models::qwen4exp {

// One greedy Qwen4 session with an external GGUF table. The trunk may
// have no PLE tensor. Of the supported table formats (IQ4_NL, Q8_0,
// BF16), only Q8_0 has this encoded row size.
[[nodiscard]] inline int Qwen4GreedyHeadRows(int n, std::uint32_t context,
                                             std::size_t row_bytes,
                                             const Dflash2Costs& costs,
                                             const Dflash2Rate& rate) {
  if (n <= 3 || context < 131072 ||
      row_bytes != core::QuantizedRowBytes(core::GgmlType::kQ8_0,
                                           kQwen4_35B_A3BGeometry.ple_head_dim))
    return n;
  // Keep the full attention block. Restore all output rows when a
  // four-row cycle would typically emit at least three tokens.
  const double ms = costs.Draft(1) + costs.Verify(4, context);
  return rate.rate() * ms < 3.0 ? 3 : n;
}

}  // namespace gufo::models::qwen4exp

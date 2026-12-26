#ifndef GUFO_FAMILIES_QWEN_QWEN4EXP_MODEL_GGUF_TRUNK_HPP_
#define GUFO_FAMILIES_QWEN_QWEN4EXP_MODEL_GGUF_TRUNK_HPP_

#include "src/families/qwen/qwen4exp_model/weights.hpp"

namespace gufo::models::qwen4exp {

/// Only the GGUF source with an explicit sidecar may defer the table check
/// to NgramTable::Open. Standalone users of ModelWeights::Bind need the table.
[[nodiscard]] std::optional<ModelWeights> BindGgufTrunk(
    const core::GgufReader& reader, bool external_ple, std::string* error_msg);

}  // namespace gufo::models::qwen4exp

#endif  // GUFO_FAMILIES_QWEN_QWEN4EXP_MODEL_GGUF_TRUNK_HPP_

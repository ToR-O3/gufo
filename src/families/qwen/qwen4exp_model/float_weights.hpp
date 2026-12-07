#ifndef GUFO_FAMILIES_QWEN_QWEN4EXP_FLOAT_WEIGHTS_HPP_
#define GUFO_FAMILIES_QWEN_QWEN4EXP_FLOAT_WEIGHTS_HPP_

#include <cstdint>
#include <gufo/ext/gguf_reader.hpp>
#include <span>

namespace gufo::models::qwen4exp {
// Bounded floating-weight upload uses one explicit round-to-nearest-even step.
std::uint16_t FloatToHalf(float value);
void DecodeFloatRow(core::GgmlType type, const void* source,
                    std::span<float> values);
}  // namespace gufo::models::qwen4exp
#endif

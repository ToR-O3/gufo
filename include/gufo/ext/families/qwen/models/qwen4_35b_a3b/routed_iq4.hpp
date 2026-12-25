#pragma once

#include <cstddef>
#include <cstdint>

namespace gufo::ext::qwen::qwen4 {

// A compiled-in backend for paired IQ4_XS gate/up expert projections of
// Qwen4-35B-A3B. Weights are [256][512][2048], inputs [tokens][2048],
// IDs [tokens][8], and each output [tokens][8][512]. Out-of-range IDs
// are unassigned slots and produce zero in both outputs. Queue work on the
// caller's HIP stream. Return false on a launch error. No host synchronization.
using RoutedIq4 = bool (*)(const void* gate, const void* up, const float* input,
                           const std::int32_t* ids, float* gate_out,
                           float* up_out, std::uint32_t tokens, void* stream);

// Optional decode projection. Same layout and stream contract as RoutedIq4.
// Write SiLU(gate) * up in FP32 to the first output. The second is scratch
// of tokens * 8 * 512 floats. Unassigned slots must produce zero.
using RoutedIq4GatedF32 = RoutedIq4;
void RegisterRoutedIq4GatedF32(RoutedIq4GatedF32 kernel);
[[nodiscard]] RoutedIq4GatedF32 GetRoutedIq4GatedF32() noexcept;

// Optional prompt-only path. The caller lends the next down projection's
// unused output on this stream. Its extent is tokens * 8 * 2048 floats,
// aligned to 16 bytes. The callback must enqueue all uses before returning.
using RoutedIq4Prefill = bool (*)(const void* gate, const void* up,
                                  const float* input, const std::int32_t* ids,
                                  float* gate_out, float* up_out,
                                  std::uint32_t tokens, void* scratch,
                                  std::size_t scratch_bytes, void* stream);

// Prompt gate/up and SwiGLU on the executor's 128-row tiles. Inputs are
// [tokens][2048] IEEE FP16. Each tile encodes expert | (tile_index << 16);
// bounds delimit 16-padded expert buckets. token_rows and slot_rows map
// each bucket row to its input token and output slot (-1 for padding).
// Write [tokens*8][512] IEEE FP16 in slot order on the caller's stream.
using RoutedIq4GatedF16 = bool (*)(const void* gate, const void* up,
                                   const void* input, const std::int32_t* tiles,
                                   std::uint32_t tile_count,
                                   const std::int32_t* bounds,
                                   const std::int32_t* token_rows,
                                   const std::int32_t* slot_rows, void* output,
                                   void* stream);
void RegisterRoutedIq4GatedF16(RoutedIq4GatedF16 kernel);
[[nodiscard]] RoutedIq4GatedF16 GetRoutedIq4GatedF16() noexcept;

// Opt in to a bounded launch. In addition to the regular tile descriptors,
// the GPU-built list may contain -1 for unused blocks; skip these before
// reading any expert bounds or weights. Also registers the ordinary path.
void RegisterRoutedIq4BoundedGatedF16(RoutedIq4GatedF16 kernel);
[[nodiscard]] bool HasRoutedIq4BoundedGatedF16() noexcept;

// Called during extension registration, before model probing or loading.
void RegisterRoutedIq4(RoutedIq4 kernel);
[[nodiscard]] RoutedIq4 GetRoutedIq4() noexcept;
void RegisterRoutedIq4Prefill(RoutedIq4Prefill kernel);
[[nodiscard]] RoutedIq4Prefill GetRoutedIq4Prefill() noexcept;

}  // namespace gufo::ext::qwen::qwen4

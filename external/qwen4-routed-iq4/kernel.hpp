#pragma once

#include <cstddef>
#include <cstdint>

bool Qwen4RoutedIq4(const void* gate, const void* up, const float* input,
                    const std::int32_t* ids, float* gate_out, float* up_out,
                    std::uint32_t tokens, void* stream);

bool Qwen4RoutedIq4GatedF32(const void* gate, const void* up, const float* input,
                            const std::int32_t* ids, float* output,
                            float* scratch, std::uint32_t tokens, void* stream);

bool Qwen4RoutedIq4Prefill(const void* gate, const void* up, const float* input,
                           const std::int32_t* ids, float* gate_out,
                           float* up_out, std::uint32_t tokens, void* scratch,
                           std::size_t scratch_bytes, void* stream);

bool Qwen4RoutedIq4GatedF16(const void* gate, const void* up, const void* input,
                            const std::int32_t* tiles, std::uint32_t tile_count,
                            const std::int32_t* bounds,
                            const std::int32_t* token_rows,
                            const std::int32_t* slot_rows, void* output,
                            void* stream);

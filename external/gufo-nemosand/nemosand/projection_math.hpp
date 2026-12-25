#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>

namespace nemosand::projection {

inline constexpr int kEmbedding = 3072;
inline constexpr int kInput = 6144;
inline constexpr int kFileRows = 4 * kEmbedding;  // K0, K1, K2, V
inline constexpr int kSkipRows = 2 * kEmbedding;
inline constexpr int kOutput = kFileRows - kSkipRows;  // K2, V
inline constexpr int kChunk = 128;
static_assert(kSkipRows % kChunk == 0 && kOutput % kChunk == 0);
inline constexpr int kRows = 256;
inline constexpr int kGroup = 32;

// Slot 0 uses a positive symmetric scale. Round the stored scale only after
// choosing the signed bytes with the full FP32 inverse, including ties.
inline void PackBlock(const _Float16* weights, std::int8_t* q, _Float16& d) {
  float peak = 0;
  for (int j = 0; j < kGroup; ++j) {
    const float w = static_cast<float>(weights[j]);
    if (!std::isfinite(w))
      throw std::invalid_argument("NemoSand: non-finite slot 0 Wkv");
    peak = std::max(peak, std::abs(w));
  }
  const float scale = peak / 127.0f;
  const float inv = scale > 0 ? 1.0f / scale : 0;
  for (int j = 0; j < kGroup; ++j) {
    const auto v = std::lround(static_cast<float>(weights[j]) * inv);
    q[j] = static_cast<std::int8_t>(std::clamp(v, -127L, 127L));
  }
  d = static_cast<_Float16>(scale);
}

// Values carry stride padding, scales do not. Only the active values are
// read by GEMV, so leave each row's padding untouched.
inline void PackRows(const _Float16* weights, int rows, int stride,
                     std::int8_t* q, _Float16* d) {
  constexpr int blocks = kInput / kGroup;
  for (int row = 0; row < rows; ++row)
    for (int b = 0; b < blocks; ++b)
      PackBlock(weights + row * kInput + b * kGroup,
                q + row * stride + b * kGroup, d[row * blocks + b]);
}

// Preserve full-file validation, including non-finite values in unused
// keys. K2 and V use the original row-wise packer, with no reordering.
inline int PackChunk(int file_row, const _Float16* weights, int stride,
                     std::int8_t* q, _Float16* d) {
  if (file_row < kSkipRows) {
    for (int i = 0; i < kChunk * kInput; ++i)
      if (!std::isfinite(static_cast<float>(weights[i])))
        throw std::invalid_argument("NemoSand: non-finite slot 0 Wkv");
    return -1;
  }
  PackRows(weights, kChunk, stride, q, d);
  return file_row - kSkipRows;
}

// Keep the gate and its threshold identical in CPU fixtures and HIP. Zero
// has a positive root here. A zero gate weight is NOT a disabled row.
#if defined(__HIP__)
__host__ __device__
#endif
    inline float Amount(float dot, float alpha, float tau) {
  const float root = sqrtf(fmaxf(fabsf(dot), 1.0e-6f));
  const float gate = 1.0f / (1.0f + expf(dot < 0 ? root : -root));
  return alpha * fminf(fmaxf(gate - tau, 0.0f), 1.0f);
}

// Only stream 2 is writable. Its gate stays in the original three-stream
// layout. The projected row starts at K2, immediately followed by V.
// The CPU test calls this same row with one lane and a scalar reduction.
template<int kThreads, class Reduce>
#if defined(__HIP__)
__device__
#endif
    inline float GateRow(int row, int lane, float* streams, const float* kv,
                         const float* gate, float alpha, float tau, float eps,
                         Reduce sum) {
  if (alpha == 0)
    return 0;
  float* x = streams + (row * 3 + 2) * kEmbedding;
  const float* key = kv + row * kOutput;
  const float* value = key + kEmbedding;
  const float* weight = gate + 2 * kEmbedding;
  float xx = 0, kk = 0;
  for (int i = lane; i < kEmbedding; i += kThreads) {
    xx = fmaf(x[i], x[i], xx);
    kk = fmaf(key[i], key[i], kk);
  }
  const float rx = 1.0f / sqrtf(sum(xx) / kEmbedding + eps);
  const float rk = 1.0f / sqrtf(sum(kk) / kEmbedding + eps);
  float dot = 0;
  for (int i = lane; i < kEmbedding; i += kThreads)
    dot = fmaf((x[i] * rx) * (key[i] * rk), weight[i], dot);
  const float d = sum(dot) / sqrtf(static_cast<float>(kEmbedding));
  const float a = Amount(d, alpha, tau);
  if (a > 0)
    for (int i = lane; i < kEmbedding; i += kThreads)
      x[i] = fmaf(a, value[i], x[i]);
  return a;
}

}  // namespace nemosand::projection

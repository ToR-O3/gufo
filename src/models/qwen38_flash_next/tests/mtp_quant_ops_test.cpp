#include <hip/hip_runtime.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <memory>
#include <numeric>
#include <stdexcept>
#include <string>
#include <vector>

#include "qwen4exp_mmq.h"
#include "src/families/qwen/kernels/ops/token.hpp"
#include "src/families/qwen/qwen4exp_engine/mtp_sampling.hpp"
#include "src/families/qwen/qwen4exp_engine/rocm/kernels.hpp"
#include "src/runtime/quant/ggml_dequant.hpp"
#include "src/runtime/sampling/sampling.hpp"

namespace q = gufo::models::qwen4exp::rocm;
namespace {

void CheckHip(hipError_t error, const char* operation) {
  if (error != hipSuccess) {
    throw std::runtime_error(std::string(operation) + ": " +
                             hipGetErrorString(error));
  }
}

struct DeviceDelete {
  void operator()(void* pointer) const { (void)hipFree(pointer); }
};

template<typename T>
auto Allocate(std::size_t count) {
  T* pointer = nullptr;
  CheckHip(hipMalloc(&pointer, count * sizeof(T)), "allocate");
  return std::unique_ptr<T, DeviceDelete>(pointer);
}

}  // namespace

// ggml quantize_row_q4_K_ref on dequantized values, in plain IEEE single
// precision (no contraction), independently of the device quantizer.
int HostNearest(float value) {
  return static_cast<int>(std::nearbyint(value));
}

float HostQkx2(const float* x, const float* w, float* the_min,
               std::uint8_t* codes) {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
  float min = x[0], max = x[0], sum_w = w[0], sum_x = sum_w * x[0];
  for (int i = 1; i < 32; ++i) {
    min = std::min(min, x[i]);
    max = std::max(max, x[i]);
    sum_w += w[i];
    sum_x += w[i] * x[i];
  }
  if (min > 0)
    min = 0;
  if (max == min) {
    std::fill_n(codes, 32, 0);
    *the_min = -min;
    return 0;
  }
  float iscale = 15.0F / (max - min);
  float scale = 1 / iscale;
  float best = 0;
  for (int i = 0; i < 32; ++i) {
    const int l = std::clamp(HostNearest(iscale * (x[i] - min)), 0, 15);
    codes[i] = static_cast<std::uint8_t>(l);
    const float diff = scale * static_cast<float>(l) + min - x[i];
    best += w[i] * (diff * diff);
  }
  for (int step = 0; step <= 20; ++step) {
    iscale = (-1.0F + 0.1F * static_cast<float>(step) + 15.0F) / (max - min);
    float sum_l = 0, sum_l2 = 0, sum_xl = 0;
    for (int i = 0; i < 32; ++i) {
      const float l = static_cast<float>(
          std::clamp(HostNearest(iscale * (x[i] - min)), 0, 15));
      sum_l += w[i] * l;
      sum_l2 += w[i] * l * l;
      sum_xl += w[i] * l * x[i];
    }
    const float det = sum_w * sum_l2 - sum_l * sum_l;
    if (det <= 0)
      continue;
    float this_scale = (sum_w * sum_xl - sum_x * sum_l) / det;
    float this_min = (sum_l2 * sum_x - sum_l * sum_xl) / det;
    if (this_min > 0) {
      this_min = 0;
      this_scale = sum_xl / sum_l2;
    }
    float error = 0;
    for (int i = 0; i < 32; ++i) {
      const float l = static_cast<float>(
          std::clamp(HostNearest(iscale * (x[i] - min)), 0, 15));
      const float diff = this_scale * l + this_min - x[i];
      error += w[i] * (diff * diff);
    }
    if (error < best) {
      for (int i = 0; i < 32; ++i)
        codes[i] = static_cast<std::uint8_t>(
            std::clamp(HostNearest(iscale * (x[i] - min)), 0, 15));
      best = error;
      scale = this_scale;
      min = this_min;
    }
  }
  *the_min = -min;
  return scale;
}

void HostQ4K(const float* x, std::uint8_t* out) {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
  float scales[8], mins[8], max_scale = 0, max_min = 0;
  std::uint8_t codes[256]{};
  for (int j = 0; j < 8; ++j) {
    const float* v = x + 32 * j;
    float sum_x2 = 0;
    for (int i = 0; i < 32; ++i)
      sum_x2 += v[i] * v[i];
    const float av_x = std::sqrt(sum_x2 / 32);
    float w[32];
    for (int i = 0; i < 32; ++i)
      w[i] = av_x + std::fabs(v[i]);
    scales[j] = HostQkx2(v, w, &mins[j], codes + 32 * j);
    max_scale = std::max(max_scale, scales[j]);
    max_min = std::max(max_min, mins[j]);
  }
  const float inv_scale = max_scale > 0 ? 63.0F / max_scale : 0.0F;
  const float inv_min = max_min > 0 ? 63.0F / max_min : 0.0F;
  std::uint8_t* packed = out + 4;
  std::fill_n(packed, 12, 0);
  std::uint8_t sc[8], m[8];
  for (int j = 0; j < 8; ++j) {
    sc[j] = std::min<std::uint8_t>(
        63, static_cast<std::uint8_t>(HostNearest(inv_scale * scales[j])));
    m[j] = std::min<std::uint8_t>(
        63, static_cast<std::uint8_t>(HostNearest(inv_min * mins[j])));
    if (j < 4) {
      packed[j] = sc[j];
      packed[j + 4] = m[j];
    } else {
      packed[j + 4] = (sc[j] & 0xF) | ((m[j] & 0xF) << 4);
      packed[j - 4] |= (sc[j] >> 4) << 6;
      packed[j] |= (m[j] >> 4) << 6;
    }
  }
  const auto d = static_cast<_Float16>(max_scale / 63.0F);
  const auto dmin = static_cast<_Float16>(max_min / 63.0F);
  std::memcpy(out, &d, 2);
  std::memcpy(out + 2, &dmin, 2);
  // A zero 6-bit scale keeps the search's codes, as ggml does.
  for (int j = 0; j < 8; ++j) {
    const float scale = static_cast<float>(d) * static_cast<float>(sc[j]);
    const float shift = static_cast<float>(dmin) * static_cast<float>(m[j]);
    for (int i = 0; scale != 0 && i < 32; ++i)
      codes[32 * j + i] = static_cast<std::uint8_t>(
          std::clamp(HostNearest((x[32 * j + i] + shift) / scale), 0, 15));
  }
  for (int byte = 0; byte < 128; ++byte)
    out[16 + byte] = codes[64 * (byte / 32) + byte % 32] |
                     (codes[64 * (byte / 32) + 32 + byte % 32] << 4);
}
// The draft head's Q4_K copy: device bytes equal the host reference, rows
// are close to their source values, and a row's projection is the same at
// every batch width.
void CheckQ4KDraftHead(bool q6, std::uint32_t kRows = 96,
                       std::uint32_t kCols = 2560) {
  const std::uint32_t kBlocks = kCols / 32;
  std::vector<std::uint8_t> source(q6 ? std::size_t{kRows} * (kCols / 256) * 210
                                      : std::size_t{kRows} * kBlocks * 34);
  std::vector<float> values(std::size_t{kRows} * kCols);
  std::uint32_t state = 0x1234567U;
  const auto next = [&] {
    state = state * 1664525U + 1013904223U;
    return state >> 8;
  };
  if (q6) {
    for (std::size_t b = 0; b < source.size() / 210; ++b) {
      gufo::quant::block_q6_K block{};
      for (auto& v : block.ql)
        v = static_cast<std::uint8_t>(next());
      for (auto& v : block.qh)
        v = static_cast<std::uint8_t>(next());
      for (auto& v : block.scales)
        v = static_cast<std::int8_t>(static_cast<int>(next() % 256) - 128);
      // Cover both 128-value halves, signed scales, constant and zero
      // blocks, and values small enough to round Q4_K sub-scales to zero.
      if (b % 7 == 1) {
        std::fill_n(block.ql, 128, 0x55);
        std::fill_n(block.qh, 64, 0xAA);
        std::fill_n(block.scales, 16, b % 2 ? 3 : -3);
      }
      const auto d = static_cast<_Float16>(
          b % 11 == 2 ? 0.0F
                      : (b % 5 == 3 ? 1.0e-5F : 1.0e-3F) *
                            static_cast<float>(1 + next() % 1000) *
                            (b % 3 == 0 ? -1.0F : 1.0F));
      std::memcpy(&block.d, &d, 2);
      std::memcpy(source.data() + b * 210, &block, 210);
      gufo::quant::DequantizeQ6_K(&block, values.data() + b * 256, 256);
    }
  } else {
    for (std::size_t b = 0; b < std::size_t{kRows} * kBlocks; ++b) {
      // Mixed scales, so some sub-blocks round to a zero 6-bit scale; a few
      // constant, positive-only, negative-only and zero blocks.
      const float scale = (b % 7 == 3 ? 1.0e-5F : 1.0e-3F) *
                          static_cast<float>(1 + next() % 1000);
      const auto d = static_cast<_Float16>(scale);
      std::memcpy(&source[b * 34], &d, 2);
      for (int i = 0; i < 32; ++i) {
        int code = static_cast<int>(next() % 255) - 127;
        if (b % 29 == 5)
          code = 17;
        else if (b % 31 == 7)
          code = std::abs(code);
        else if (b % 37 == 11)
          code = -std::abs(code);
        else if (b % 41 == 13)
          code = 0;
        source[b * 34 + 2 + i] =
            static_cast<std::uint8_t>(static_cast<std::int8_t>(code));
        values[b * 32 + i] =
            static_cast<float>(static_cast<std::int8_t>(code)) *
            static_cast<float>(d);
      }
    }
  }
  const std::size_t bytes = std::size_t{kRows} * (kCols / 256) * 144;
  auto device_source = Allocate<std::uint8_t>(source.size());
  auto device_q4 = Allocate<std::uint8_t>(bytes);
  CheckHip(hipMemcpy(device_source.get(), source.data(), source.size(),
                     hipMemcpyHostToDevice),
           "source rows");
  if (q6)
    q::QuantizeQ6_KToQ4K(device_source.get(), device_q4.get(), kRows, kCols,
                         nullptr);
  else
    q::QuantizeQ8_0ToQ4K(device_source.get(), device_q4.get(), kRows, kCols,
                         nullptr);
  std::vector<std::uint8_t> actual(bytes);
  CheckHip(
      hipMemcpy(actual.data(), device_q4.get(), bytes, hipMemcpyDeviceToHost),
      "Q4_K rows");
  std::vector<std::uint8_t> unchanged(source.size());
  CheckHip(hipMemcpy(unchanged.data(), device_source.get(), source.size(),
                     hipMemcpyDeviceToHost),
           "source rows after quantization");
  if (unchanged != source)
    throw std::runtime_error("draft quantization changed the target head");
  std::vector<std::uint8_t> expected(bytes);
  for (std::size_t sb = 0; sb < bytes / 144; ++sb)
    HostQ4K(values.data() + sb * 256, expected.data() + sb * 144);
  for (std::size_t sb = 0; sb < bytes / 144; ++sb) {
    if (std::memcmp(&actual[sb * 144], &expected[sb * 144], 144) == 0)
      continue;
    std::string detail;
    for (int i = 0; i < 144; ++i)
      if (actual[sb * 144 + i] != expected[sb * 144 + i])
        detail += " [" + std::to_string(i) + "] " +
                  std::to_string(actual[sb * 144 + i]) + "/" +
                  std::to_string(expected[sb * 144 + i]);
    throw std::runtime_error(
        "Q4_K superblock " + std::to_string(sb) +
        " differs from the reference (device/host):" + detail.substr(0, 400));
  }
  // Reconstruction error relative to the source values.
  double error = 0, norm = 0;
  for (std::size_t sb = 0; sb < bytes / 144; ++sb) {
    const std::uint8_t* block = actual.data() + sb * 144;
    _Float16 d, dmin;
    std::memcpy(&d, block, 2);
    std::memcpy(&dmin, block + 2, 2);
    const std::uint8_t* packed = block + 4;
    for (int j = 0; j < 8; ++j) {
      const int sc = j < 4
                         ? packed[j] & 63
                         : (packed[j + 4] & 0xF) | ((packed[j - 4] >> 6) << 4);
      const int m = j < 4 ? packed[j + 4] & 63
                          : (packed[j + 4] >> 4) | ((packed[j] >> 6) << 4);
      for (int i = 0; i < 32; ++i) {
        const int byte = 32 * (j / 2) + i;
        const int code = (block[16 + byte] >> (4 * (j % 2))) & 0xF;
        const double value = double(d) * sc * code - double(dmin) * m;
        const double reference = values[sb * 256 + 32 * j + i];
        error += (value - reference) * (value - reference);
        norm += reference * reference;
      }
    }
  }
  if (!(std::sqrt(error / norm) < 0.1))
    throw std::runtime_error("Q4_K draft head reconstruction error");
  // One projection of eight rows against eight projections of one row.
  constexpr int kTokens = 8;
  std::vector<float> x(std::size_t{kTokens} * kCols);
  for (auto& v : x)
    v = static_cast<float>(static_cast<int>(next() % 2001) - 1000) / 997.0F;
  auto device_x = Allocate<float>(x.size());
  auto ids = Allocate<std::int32_t>(kTokens);
  auto batch = Allocate<float>(std::size_t{kTokens} * kRows);
  auto single = Allocate<float>(std::size_t{kTokens} * kRows);
  CheckHip(hipMemcpy(device_x.get(), x.data(), x.size() * sizeof(float),
                     hipMemcpyHostToDevice),
           "draft head input");
  CheckHip(hipMemset(ids.get(), 0, kTokens * sizeof(std::int32_t)),
           "draft head ids");
  if (qwen4exp_mmq_moe_vec(12, device_q4.get(), device_x.get(), ids.get(),
                           batch.get(), kRows, kCols, kTokens, 1, 1,
                           nullptr) != 0)
    throw std::runtime_error("batched Q4_K draft head projection");
  for (int t = 0; t < kTokens; ++t)
    if (qwen4exp_mmq_moe_vec(12, device_q4.get(), device_x.get() + t * kCols,
                             ids.get(), single.get() + t * kRows, kRows, kCols,
                             1, 1, 1, nullptr) != 0)
      throw std::runtime_error("single-row Q4_K draft head projection");
  std::vector<float> batched(std::size_t{kTokens} * kRows);
  std::vector<float> rows(batched.size());
  CheckHip(hipMemcpy(batched.data(), batch.get(),
                     batched.size() * sizeof(float), hipMemcpyDeviceToHost),
           "batched draft logits");
  CheckHip(hipMemcpy(rows.data(), single.get(), rows.size() * sizeof(float),
                     hipMemcpyDeviceToHost),
           "single-row draft logits");
  if (!std::all_of(batched.begin(), batched.end(),
                   [](float v) { return std::isfinite(v); }) ||
      !std::all_of(rows.begin(), rows.end(),
                   [](float v) { return std::isfinite(v); }) ||
      std::memcmp(batched.data(), rows.data(), rows.size() * sizeof(float)))
    throw std::runtime_error("Q4_K draft logits depend on the batch width");
  // Executor::Dense projects the draft head with the dense kernel at 1..8
  // rows; every width must round each row like the routed single-row
  // projection, or a seeded sampled draft depends on concurrent sessions.
  const std::size_t q8_row = qwen4exp_mmq_q8_1_bytes(kTokens, kCols) / kTokens;
  auto device_q8_1 = Allocate<std::uint8_t>(q8_row * kTokens);
  auto dense = Allocate<float>(std::size_t{kTokens} * kRows);
  if (qwen4exp_mmq_quantize_q8_1(device_x.get(), device_q8_1.get(), kTokens,
                                 kCols, nullptr) != 0)
    throw std::runtime_error("draft head input quantization");
  std::vector<float> got(std::size_t{kTokens} * kRows);
  for (int width = 1; width <= kTokens; ++width)
    for (int start = 0; start + width <= kTokens; start += width) {
      if (qwen4exp_mmq_q4_K_dense_vec_preq(
              device_q4.get(), device_q8_1.get() + start * q8_row, dense.get(),
              kRows, width, kCols, nullptr) != 0)
        throw std::runtime_error("dense Q4_K draft head projection");
      const std::size_t count = std::size_t(width) * kRows;
      CheckHip(hipMemcpy(got.data(), dense.get(), count * sizeof(float),
                         hipMemcpyDeviceToHost),
               "dense draft logits");
      if (std::memcmp(got.data(), rows.data() + start * kRows,
                      count * sizeof(float)) != 0)
        throw std::runtime_error("dense Q4_K draft logits of width " +
                                 std::to_string(width) +
                                 " differ from the single-row projection");
    }
  std::cout << "Q4_K draft head: reference bytes, reconstruction and "
               "batch-width invariance passed\n";
}

// The greedy draft head's sketch route: every row within the margin of the
// largest sketch logit gets the dense kernel's logit bit for bit, every other
// row its sketch logit, the counters return to zero, and the argmax matches.
void CheckQ4KSketch() {
  // Not a multiple of the sketch kernel's 32 rows per block.
  constexpr std::uint32_t kRows = 4133, kCols = 2560, kBlocks = kCols / 32;
  std::uint32_t state = 0x9E3779B9U;
  const auto next = [&] {
    state = state * 1664525U + 1013904223U;
    return state >> 8;
  };
  std::vector<std::uint8_t> q8(std::size_t{kRows} * kBlocks * 34);
  for (std::size_t b = 0; b < std::size_t{kRows} * kBlocks; ++b) {
    const auto d =
        static_cast<_Float16>(1.0e-4F * static_cast<float>(1 + next() % 100) *
                              (b % 53 == 3 ? 0.0F : 1.0F));
    std::memcpy(&q8[b * 34], &d, 2);
    for (int i = 0; i < 32; ++i)
      q8[b * 34 + 2 + i] = static_cast<std::uint8_t>(
          static_cast<std::int8_t>(static_cast<int>(next() % 255) - 127));
  }
  const std::size_t q4_bytes = std::size_t{kRows} * (kCols / 256) * 144;
  const std::size_t groups = std::size_t{kRows} * kBlocks;
  auto device_q8 = Allocate<std::uint8_t>(q8.size());
  auto device_q4 = Allocate<std::uint8_t>(q4_bytes);
  auto codes = Allocate<q::DraftSketchGroup>(groups);
  auto scales = Allocate<std::uint8_t>(groups);
  auto row_scales = Allocate<float>(kRows);
  auto counters = Allocate<std::uint32_t>(2);
  CheckHip(
      hipMemcpy(device_q8.get(), q8.data(), q8.size(), hipMemcpyHostToDevice),
      "sketch Q8_0 rows");
  CheckHip(hipMemset(counters.get(), 0, 2 * sizeof(std::uint32_t)),
           "sketch counters");
  q::QuantizeQ8_0ToQ4K(device_q8.get(), device_q4.get(), kRows, kCols, nullptr);
  q::SketchQ4K(device_q4.get(), codes.get(), scales.get(), row_scales.get(),
               kRows, kCols, nullptr);
  const std::size_t q8_row = qwen4exp_mmq_q8_1_bytes(1, kCols);
  auto device_x = Allocate<float>(kCols);
  auto x_q8 = Allocate<std::uint8_t>(q8_row);
  auto exact = Allocate<float>(kRows);
  auto approx = Allocate<float>(kRows);
  auto mixed = Allocate<float>(kRows);
  std::vector<float> x(kCols), e(kRows), a(kRows), m(kRows), again(kRows);
  constexpr float kMargin = 10.0F;
  std::size_t total_candidates = 0;
  double error = 0, norm = 0;
  for (int input = 0; input < 8; ++input) {
    // Inputs with one dominant direction give the head a clear argmax, as a
    // confident draft has; the others leave many close logits.
    const int spike = static_cast<int>(next() % kRows);
    for (std::uint32_t i = 0; i < kCols; ++i)
      x[i] =
          static_cast<float>(static_cast<int>(next() % 2001) - 1000) / 400.0F;
    if (input % 2 == 0) {
      for (std::uint32_t i = 0; i < kCols; ++i) {
        const std::size_t b =
            (std::size_t{static_cast<std::uint32_t>(spike)} * kBlocks +
             i / 32) *
                34 +
            2 + i % 32;
        x[i] += 0.05F * static_cast<float>(static_cast<std::int8_t>(q8[b]));
      }
    }
    CheckHip(hipMemcpy(device_x.get(), x.data(), kCols * sizeof(float),
                       hipMemcpyHostToDevice),
             "sketch input");
    if (qwen4exp_mmq_quantize_q8_1(device_x.get(), x_q8.get(), 1, kCols,
                                   nullptr) != 0 ||
        qwen4exp_mmq_q4_K_dense_vec_preq(device_q4.get(), x_q8.get(),
                                         exact.get(), kRows, 1, kCols,
                                         nullptr) != 0 ||
        qwen4exp_mmq_q4_K_sketch_vec_preq(
            codes.get(), scales.get(), row_scales.get(), device_q4.get(),
            x_q8.get(), approx.get(), counters.get(), kRows, kCols, -INFINITY,
            nullptr) != 0)
      throw std::runtime_error("sketch reference projections");
    for (int pass = 0; pass < 2; ++pass) {
      if (qwen4exp_mmq_q4_K_sketch_vec_preq(
              codes.get(), scales.get(), row_scales.get(), device_q4.get(),
              x_q8.get(), mixed.get(), counters.get(), kRows, kCols, kMargin,
              nullptr) != 0)
        throw std::runtime_error("sketch projection");
      CheckHip(hipMemcpy(pass == 0 ? m.data() : again.data(), mixed.get(),
                         kRows * sizeof(float), hipMemcpyDeviceToHost),
               "sketch logits");
    }
    std::uint32_t words[2];
    CheckHip(
        hipMemcpy(words, counters.get(), sizeof(words), hipMemcpyDeviceToHost),
        "sketch counters");
    if (words[0] != 0 || words[1] != 0)
      throw std::runtime_error("sketch counters not cleared");
    if (std::memcmp(m.data(), again.data(), kRows * sizeof(float)) != 0)
      throw std::runtime_error("sketch logits differ between passes");
    CheckHip(hipMemcpy(e.data(), exact.get(), kRows * sizeof(float),
                       hipMemcpyDeviceToHost),
             "exact logits");
    CheckHip(hipMemcpy(a.data(), approx.get(), kRows * sizeof(float),
                       hipMemcpyDeviceToHost),
             "approximate logits");
    const float top = *std::max_element(a.begin(), a.end());
    for (std::uint32_t r = 0; r < kRows; ++r) {
      const bool candidate = a[r] >= top - kMargin;
      total_candidates += candidate;
      const float want = candidate ? e[r] : a[r];
      if (std::memcmp(&m[r], &want, sizeof(float)) != 0)
        throw std::runtime_error("sketch row " + std::to_string(r) +
                                 (candidate ? " (candidate)" : "") + ": " +
                                 std::to_string(m[r]) + " vs " +
                                 std::to_string(want));
      error += double(a[r] - e[r]) * (a[r] - e[r]);
      norm += double(e[r]) * e[r];
    }
    // An unbounded margin rescores every row, 32 per wave.
    if (qwen4exp_mmq_q4_K_sketch_vec_preq(
            codes.get(), scales.get(), row_scales.get(), device_q4.get(),
            x_q8.get(), mixed.get(), counters.get(), kRows, kCols, INFINITY,
            nullptr) != 0)
      throw std::runtime_error("sketch projection, every row");
    CheckHip(hipMemcpy(again.data(), mixed.get(), kRows * sizeof(float),
                       hipMemcpyDeviceToHost),
             "rescored logits");
    if (std::memcmp(again.data(), e.data(), kRows * sizeof(float)) != 0)
      throw std::runtime_error("rescoring every row differs from the head");
    const auto first_max = [](const std::vector<float>& v) {
      return std::max_element(v.begin(), v.end()) - v.begin();
    };
    if (first_max(m) != first_max(e))
      throw std::runtime_error("sketch argmax differs from the exact head");
  }
  if (!(std::sqrt(error / norm) < 0.5))
    throw std::runtime_error("sketch logit error " +
                             std::to_string(std::sqrt(error / norm)));
  std::cout << "Q4_K draft head sketch: exact candidate rows, argmax and "
               "counters passed (relative error "
            << std::sqrt(error / norm) << ", " << total_candidates / 8.0
            << " candidates per input)\n";
}

int main() {
  try {
    CheckQ4KDraftHead(false);
    CheckQ4KDraftHead(true);
    for (const auto rows : {1U, 3U, 33U})
      CheckQ4KDraftHead(true, rows, 256);
    CheckQ4KSketch();
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}

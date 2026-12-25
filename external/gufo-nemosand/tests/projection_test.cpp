#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <vector>

#include "nemosand/projection_math.hpp"

#ifdef NDEBUG
#error "projection tests require assertions"
#endif

namespace {
using namespace nemosand::projection;

void Quantization() {
  std::array<_Float16, kGroup> weights{};
  std::array<std::int8_t, kGroup> q;
  _Float16 scale = 1;
  PackBlock(weights.data(), q.data(), scale);
  assert(scale == 0);
  assert(std::all_of(q.begin(), q.end(), [](int i) { return i == 0; }));

  // With the stored half scale, 23/64 would round to 63, not 64.
  weights[0] = static_cast<_Float16>(23.0f / 32);
  weights[1] = static_cast<_Float16>(-23.0f / 32);
  weights[2] = static_cast<_Float16>(23.0f / 64);
  weights[3] = static_cast<_Float16>(-23.0f / 64);
  PackBlock(weights.data(), q.data(), scale);
  assert(static_cast<float>(scale) == 0.0056610107421875f);
  assert(q[0] == 127 && q[1] == -127 && q[2] == 64 && q[3] == -64);
  weights.back() =
      static_cast<_Float16>(std::numeric_limits<float>::infinity());
  bool rejected = false;
  try {
    PackBlock(weights.data(), q.data(), scale);
  } catch (const std::invalid_argument&) {
    rejected = true;
  }
  assert(rejected);
}

void RowPadding() {
  constexpr int stride = 6400;
  std::vector<_Float16> w(2 * kInput);
  std::vector<std::int8_t> q(2 * stride, -128);
  std::vector<_Float16> d(2 * kInput / kGroup);
  w[kInput - 1] = 127;
  w[kInput] = -254;
  PackRows(w.data(), 2, stride, q.data(), d.data());
  assert(q[kInput - 1] == 127 && q[stride] == -127);
  assert(d[kInput / kGroup - 1] == 1 && d[kInput / kGroup] == 2);
  for (int i = kInput; i < stride; ++i)
    assert(q[i] == -128 && q[i + stride] == -128);
}

// Evaluate one sparse projection with two distinct scales, then compare the
// production gate at full width against a closed-form, double-precision oracle.
void Residual() {
  std::array<_Float16, 2 * kGroup> w{};
  w[0] = 1;
  w[1] = 127;
  w[32] = -1;
  w[33] = static_cast<_Float16>(-63.5f);
  std::array<std::int8_t, 2 * kGroup> q;
  _Float16 d0, d1;
  PackBlock(w.data(), q.data(), d0);
  PackBlock(w.data() + kGroup, q.data() + kGroup, d1);
  const float key = 3.0f * q[0] * d0 + q[32] * d1;
  assert(key == 2.0f);

  constexpr float eps = 0.25f;
  constexpr int row = 1;
  constexpr int start = (row * 3 + 2) * kEmbedding;
  const auto sum = [](float x) { return x; };
  std::vector<float> kv(3 * kOutput, -9);
  std::fill_n(kv.begin() + row * kOutput, kEmbedding, key);
  std::fill_n(kv.begin() + row * kOutput + kEmbedding, kEmbedding, 5);
  std::vector<float> gate(3 * kEmbedding, -17);
  std::fill_n(gate.begin() + 2 * kEmbedding, kEmbedding, 0);
  for (float sign : {-1.0f, 0.0f, 1.0f}) {
    gate.back() = sign * 64;
    std::vector<float> streams(3 * 3 * kEmbedding, 3);
    const auto apply = [&](float alpha, float tau) {
      return GateRow<1>(row, 0, streams.data(), kv.data(), gate.data(), alpha,
                        tau, eps, sum);
    };
    assert(apply(0.0f, 0.0f) == 0);
    assert(apply(0.8f, 1.0f) == 0);
    assert(std::all_of(streams.begin(), streams.end(),
                       [](float v) { return v == 3; }));
    const double dot = 6.0 * sign * 64 / std::sqrt(9.25 * 4.25 * 3072);
    const double z = std::sqrt(std::max(std::abs(dot), 1e-6));
    const double g = 1.0 / (1.0 + std::exp(dot < 0 ? z : -z));
    const double expected = 0.8 * (g - 0.05);
    assert(std::abs(apply(0.8f, 0.05f) - expected) < 2e-7);
    for (int i = 0; i < 9 * kEmbedding; ++i) {
      if (i >= start && i < start + kEmbedding)
        assert(std::abs(streams[i] - (3 + expected * 5)) < 1e-6);
      else
        assert(streams[i] == 3);
    }
  }
}
}  // namespace

int main() {
  Quantization();
  RowPadding();
  Residual();
  std::cout << "projection: CPU Q8, sparse dot and residual gate passed\n";
}

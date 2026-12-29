// Compare each retained row with the full four-output CPU reference.
// Stream one chunk at a time. No model assets or accelerator are required.
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <vector>

#include "nemosand/projection_math.hpp"

namespace {
using namespace nemosand::projection;
constexpr int stride = 6400, scales = kInput / kGroup;

// Mirror GemvQ8's 16 products per lane, scaled stripe and XOR reduction.
float Dot(const std::int8_t* q, const _Float16* d, const float* x) {
  std::array<float, 32> v{};
  for (int lane = 0; lane < 32; ++lane) {
    for (int i = lane * 16; i < kInput; i += 512) {
      float t = 0;
      for (int j = 0; j < 16; ++j)
        t = std::fma(float(q[i + j]), x[i + j], t);
      v[lane] = std::fma(float(d[i / 32]), t, v[lane]);
    }
  }
  for (int o = 16; o; o /= 2)
    for (int i = 0; i < o; i++)
      v[i] += v[i + o];
  return v[0];
}

void Compare() {
  static_assert(kFileRows == 12288 && kOutput == 6144 && kInput == 6144);
  std::vector<_Float16> w(kChunk * kInput), d(kChunk * scales), ref_d(d.size());
  std::vector<std::int8_t> q(kChunk * stride, -128), ref_q(q);
  std::array<float, kInput> x{};
  std::vector<float> full(12288), compact(6144);
  std::uint32_t seed = 83;
  auto draw = [&]() {
    seed = 1664525u * seed + 1013904223u;
    return (float(seed >> 16) - 32768.0f) * 0x1p-20f;
  };
  for (auto& a : x)
    a = draw();
  int written = 0;
  for (int f = 0; f < 12288; f += kChunk) {
    for (auto& a : w)
      a = static_cast<_Float16>(draw());
    PackRows(w.data(), kChunk, stride, ref_q.data(), ref_d.data());
    const int offset = PackChunk(f, w.data(), stride, q.data(), d.data());
    for (int j = 0; j < kChunk; ++j)
      full[f + j] = Dot(&ref_q[j * stride], &ref_d[j * scales], x.data());
    if (f < 6144) {
      assert(offset == -1);
      continue;
    }
    assert(offset == written);
    assert(q == ref_q);
    assert(std::memcmp(d.data(), ref_d.data(), d.size() * sizeof(_Float16)) ==
           0);
    for (int j = 0; j < kChunk; ++j)
      compact[offset + j] = Dot(&q[j * stride], &d[j * scales], x.data());
    written += kChunk;
  }
  assert(written == 6144);
  assert(std::memcmp(full.data() + 6144, compact.data(),
                     6144 * sizeof(float)) == 0);
  w.back() = static_cast<_Float16>(std::numeric_limits<float>::infinity());
  for (int f : {0, 6016, 6144, 12160}) {
    bool caught = false;
    try {
      PackChunk(f, w.data(), stride, q.data(), d.data());
    } catch (const std::invalid_argument&) {
      caught = true;
    }
    assert(caught);
  }
  std::cout << "PASS K2/V: 12288 file rows, 6144 packed rows, FP16 scales, Q8 "
               "bytes and 6144 FP32 outputs bit-exact\n";
}
}  // namespace

int main() {
  Compare();
}

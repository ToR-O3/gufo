#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "full_reference.hpp"
#include "nemosand/projection_math.hpp"
using namespace nemosand::projection;
static_assert(full_reference::projection::kOutput == 12288 && kOutput == 6144);

// Evaluate the shared-memory add tree by recording per-thread partial sums
// in two dry passes, then run the real 256-lane update with those sums.
template<class F>
float emulate(F gate) {
  std::array<std::array<float, 256>, 3> slots{};
  std::array<float, 3> totals{};
  float applied = 0;
  for (int pass = 0; pass < 3; ++pass) {
    for (int lane = 0; lane < 256; ++lane) {
      int j = 0;
      float a = gate(
          lane,
          [&](float v) {
            slots[j][lane] = v;
            return totals[j++];
          },
          pass == 2);
      if (!lane)
        applied = a;
      else
        assert(a == applied);
    }
    for (int j = 0; j < 3; ++j) {
      auto p = slots[j];
      for (int d = 128; d; d /= 2)
        for (int i = 0; i < d; ++i)
          p[i] += p[i + d];
      totals[j] = p[0];
    }
  }
  return applied;
}
int main() {
  std::uint32_t seed = 510;
  auto sample = [&]() {
    seed = 1664525 * seed + 1013904223;
    return float(seed >> 8) * 0x1p-23f - 1.0f;
  };
  int compared = 0, fired = 0;
  for (int n :
       {1, 2, 3, 4, 5, 6, 7, 8, 9, 31, 32, 33, 127, 128, 129, 255, 256}) {
    std::vector<float> full(n * 12288), kv(n * 6144), a(n * 9216), w(9216);
    for (auto& x : full)
      x = sample();
    for (auto& x : w)
      x = sample();
    for (auto& x : a)
      x = sample();
    auto b = a;
    std::vector<float> scratch = a;
    for (int row = 0; row < n; ++row) {
      std::copy_n(&full[row * 12288 + 6144], 6144, &kv[row * 6144]);
      float alpha = row % 7 ? 0.8f : 0.f;
      float tau = row % 5 ? 0.05f : 1.0f;
      auto test = [&](bool original) {
        return emulate([&](int l, auto sum, bool final) {
          if (!l && !final)
            std::copy_n(&(original ? a : b)[row * 9216], 9216,
                        &scratch[row * 9216]);
          auto& dst = final ? (original ? a : b) : scratch;
          if (original)
            return full_reference::projection::GateRow<256>(
                row, l, dst.data(), full.data(), w.data(), alpha, tau, 1.e-5f,
                sum);
          return GateRow<256>(row, l, dst.data(), kv.data(), w.data(), alpha,
                              tau, 1.e-5f, sum);
        });
      };
      const auto start = row * 9216;
      float p = test(true);
      float q = test(false);
      assert(std::memcmp(&p, &q, sizeof p) == 0);
      assert(std::memcmp(&a[start], &b[start], 9216 * sizeof(float)) == 0);
      compared++;
      if (p > 0)
        ++fired;
    }
  }
  assert(fired > 0 && fired < compared);
  printf(
      "K2+V vs original: 17 shapes, %d positions (%d fired), all amounts and "
      "%d residuals bit-identical\n",
      compared, fired, compared * 9216);
}

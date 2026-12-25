#include <hip/hip_runtime.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kernel.hpp"

namespace {
void Check(hipError_t error) {
  if (error != hipSuccess)
    throw std::runtime_error(hipGetErrorString(error));
}

template<typename T>
class Buffer {
public:
  explicit Buffer(size_t size) { Check(hipMalloc(&ptr, size * sizeof(T))); }
  ~Buffer() { (void)hipFree(ptr); }
  Buffer(const Buffer&) = delete;
  Buffer& operator=(const Buffer&) = delete;
  T* ptr{};
};

constexpr std::array<int, 16> codes{-127, -104, -83, -65, -49, -35, -22, -10,
                                    1,    13,   25,  38,  53,  69,  89,  113};
constexpr size_t expert_bytes = 512 * 8 * 136;

// Even tokens have a one-hot input. Odd tokens also exercise the reduction
// tree across four adjacent columns. Up starts one expert later than gate.
void Run(const unsigned char* weights, unsigned tokens, bool all_invalid,
         bool matrix = false) {
  constexpr size_t guard = 32;
  constexpr float sentinel = 1234567.0f;
  const size_t slots = size_t{tokens} * 8, values = slots * 512;
  std::vector<float> x(size_t{tokens} * 2048);
  std::vector<std::int32_t> ids(slots);
  for (unsigned t = 0; t < tokens; ++t) {
    x[size_t{t} * 2048] = float(1 + t % 241);
    if (t % 2) {
      x[size_t{t} * 2048 + 1] = 0x1p20f;
      x[size_t{t} * 2048 + 2] = -0x1p20f;
      x[size_t{t} * 2048 + 19] = 1.0f;  // High nibble of logical lane 3.
    }
    for (unsigned j = 0; j < 8; ++j) {
      const unsigned i = 8 * t + j;
      int id = int((i / 7) % 256);
      if (all_invalid || i % 97 == 0)
        id = (i % 2 == 0) ? -1 : 256;
      ids[i] = id;
    }
  }
  Buffer<float> in(x.size()), gate(values + 2 * guard), up(values + 2 * guard);
  Buffer<std::int32_t> index(slots);
  Check(hipMemcpy(in.ptr, x.data(), x.size() * sizeof(float),
                  hipMemcpyHostToDevice));
  Check(hipMemcpy(index.ptr, ids.data(), slots * sizeof(int32_t),
                  hipMemcpyHostToDevice));
  std::vector<float> host(values + 2 * guard, sentinel);
  for (auto* out : {gate.ptr, up.ptr})
    Check(hipMemcpy(out, host.data(), host.size() * sizeof(float),
                    hipMemcpyHostToDevice));
  if (matrix) {
    const size_t scratch_floats = std::min(tokens, 2048u) * 8ull * 2048;
    Buffer<float> scratch(scratch_floats);
    if (Qwen4RoutedIq4Prefill(weights, weights + expert_bytes, in.ptr,
                              index.ptr, gate.ptr + guard, up.ptr + guard,
                              tokens, scratch.ptr, 1, nullptr))
      throw std::runtime_error("accepted insufficient prefill scratch");
    if (!Qwen4RoutedIq4Prefill(weights, weights + expert_bytes, in.ptr,
                               index.ptr, gate.ptr + guard, up.ptr + guard,
                               tokens, scratch.ptr,
                               scratch_floats * sizeof(float), nullptr))
      throw std::runtime_error("matrix projection launch failed");
    Check(hipDeviceSynchronize());
  } else if (!Qwen4RoutedIq4(weights, weights + expert_bytes, in.ptr, index.ptr,
                             gate.ptr + guard, up.ptr + guard, tokens,
                             nullptr)) {
    throw std::runtime_error("projection launch failed");
  }
  for (int side = 0; side < 2; ++side) {
    Check(hipMemcpy(host.data(), side ? up.ptr : gate.ptr,
                    host.size() * sizeof(float), hipMemcpyDeviceToHost));
    for (size_t j = 0; j < guard; ++j)
      if (host[j] != sentinel || host[guard + values + j] != sentinel)
        throw std::runtime_error("projection wrote past its output");
    for (size_t i = 0; i < slots; ++i)
      for (unsigned row = 0; row < 512; ++row) {
        float want = 0;
        if (static_cast<unsigned>(ids[i]) < 256) {
          want = codes[(ids[i] + side + row) % 16] * x[(i / 8) * 2048];
          if ((i / 8) % 2) {
            // Code zero is -127. Physical lanes must keep the scalar order
            // (lane 0 + lane 2) + (lane 1 + lane 3) through cancellation.
            constexpr float lane1 = -127.0f * 0x1p20f;
            want = (want - lane1) + (lane1 - 127.0f);
          }
        }
        if (host[guard + i * 512 + row] != want)
          throw std::runtime_error("incorrect routed slot " +
                                   std::to_string(i) + " at row " +
                                   std::to_string(row) + " with " +
                                   std::to_string(tokens) + " tokens");
      }
  }
}
// Compare the joined verifier to its ordinary <=8-row chunks bit for bit.
// Include singleton, repeated, invalid and odd expert counts. The first row
// also has a known exact result: the sigmoid rounds to either 0 or 1.
void CheckDecode(const unsigned char* weights, unsigned tokens) {
  const size_t slots = tokens * 8, values = slots * 512;
  std::vector<float> x(tokens * 2048);
  std::vector<std::int32_t> ids(slots);
  x[0] = 32.0f;
  for (unsigned t = 1; t < tokens; ++t)
    x[t * 2048] = (int(t % 17) - 8) / 128.0f;
  for (size_t i = 0; i < slots; ++i)
    ids[i] = i % 37 == 0 ? -1 : int((i * 13 + i / 8) % 31);
  Buffer<float> in(x.size()), gate(values), scratch(values);
  Buffer<std::int32_t> index(slots);
  Check(hipMemcpy(in.ptr, x.data(), x.size() * sizeof(float), hipMemcpyHostToDevice));
  Check(hipMemcpy(index.ptr, ids.data(), slots * sizeof(ids[0]), hipMemcpyHostToDevice));
  const auto run = [&](unsigned step) {
    Check(hipMemset(gate.ptr, 0xff, values * sizeof(float)));
    for (unsigned t = 0; t < tokens; t += step)
      if (!Qwen4RoutedIq4GatedF32(weights, weights + expert_bytes,
                                  in.ptr + t * 2048, index.ptr + t * 8,
                                  gate.ptr + t * 4096, scratch.ptr + t * 4096,
                                  std::min(step, tokens - t), nullptr))
        throw std::runtime_error("FP32 gate/up launch failed");
    std::vector<float> out(values);
    Check(hipMemcpy(out.data(), gate.ptr, values * sizeof(float), hipMemcpyDeviceToHost));
    return out;
  };
  const auto chunks = run(8);
  const auto joined = run(tokens);
  if (std::memcmp(chunks.data(), joined.data(), values * sizeof(float)) != 0)
    throw std::runtime_error("joined FP32 gate/up differs from chunked decode");
  for (size_t i = 0; i < values; ++i) {
    const auto id = ids[i / 512];
    if (!std::isfinite(joined[i]) || (id < 0 && joined[i] != 0))
      throw std::runtime_error("invalid FP32 routed result");
    if (i < 4096 && id >= 0) {
      const float g = codes[(id + i) % 16] * x[0];
      const float u = codes[(id + i + 1) % 16] * x[0];
      if (joined[i] != (g > 0 ? g * u : 0.0f))
        throw std::runtime_error("incorrect FP32 gate/up activation");
    }
  }
}

// Deliberately permute both maps. The second tile ends at a partial
// bucket and must leave the padding and guards untouched.
void CheckFused(const unsigned char* weights, unsigned slots) {
  const unsigned tokens = (slots + 7) / 8, padded = (slots + 15) & ~15u;
  std::vector<_Float16> x(tokens * 2048);
  std::vector<std::int32_t> token(padded, -1), slot(padded, -1);
  for (unsigned i = 0; i < tokens; ++i) {
    x[i * 2048] = static_cast<_Float16>((int(i) - 8) / 128.f);
    x[i * 2048 + 16] = static_cast<_Float16>(1.f / 256);
  }
  for (unsigned i = 0; i < slots; ++i) {
    slot[i] = (i * 37) % slots;
    token[i] = slot[i] / 8;
  }
  std::array<std::int32_t, 3> bounds{0, static_cast<int>(padded),
                                     static_cast<int>(padded)};
  std::array<std::int32_t, 4> tiles{-1, 1 << 16, 0, -1};
  const auto upload = [](auto& dev, const auto& v) {
    Check(hipMemcpy(dev.ptr, v.data(), v.size() * sizeof(v[0]),
                    hipMemcpyHostToDevice));
  };
  Buffer<_Float16> in(x.size()), out((slots + 1) * 512);
  Buffer<std::int32_t> ti(tiles.size()), bo(bounds.size()), tr(padded),
      sr(padded);
  upload(in, x);
  upload(ti, tiles);
  upload(bo, bounds);
  upload(tr, token);
  upload(sr, slot);
  Check(hipMemset(out.ptr, 0xff, (slots + 1) * 512 * sizeof(_Float16)));
  if (!Qwen4RoutedIq4GatedF16(weights, weights + expert_bytes, in.ptr, ti.ptr,
                              tiles.size(), bo.ptr, tr.ptr, sr.ptr, out.ptr,
                              nullptr))
    throw std::runtime_error("fused prefill launch failed");
  std::vector<_Float16> result((slots + 1) * 512);
  Check(hipMemcpy(result.data(), out.ptr, result.size() * sizeof(result[0]),
                  hipMemcpyDeviceToHost));
  for (unsigned i = 0; i < slots; ++i) {
    const double a = x[i / 8 * 2048], b = x[i / 8 * 2048 + 16];
    for (unsigned j = 0; j < 512; ++j) {
      const double g = a * codes[j % 16] + b * codes[0];
      const double u = a * codes[(j + 1) % 16] + b * codes[0];
      const auto want = static_cast<_Float16>(g * u / (1 + std::exp(-g)));
      if (result[i * 512 + j] != want)
        throw std::runtime_error("fused SwiGLU or slot map differs from CPU");
    }
  }
  for (unsigned j = slots * 512; j < result.size(); ++j)
    if (!std::isnan(static_cast<float>(result[j])))
      throw std::runtime_error("fused prefill overwrote the output guard");
}

// Exercise the server's 512 + 1536 split using dense fractional activations.
// The expert groups and WMMA columns change when the second launch starts.
void CheckPrefillSplit(const unsigned char* weights) {
  constexpr unsigned tokens = 2048, split = 512;
  constexpr size_t slots = tokens * 8, values = slots * 512;
  std::vector<float> input(tokens * 2048);
  std::vector<std::int32_t> ids(slots);
  for (size_t i = 0; i < input.size(); ++i)
    input[i] = (int((i * 67 + i / 2048 * 29) % 251) - 125) / 73.0f;
  for (size_t i = 0; i < slots; ++i)
    ids[i] = i % 129 == 0 ? -1 : int((i * 103 + i / 8) % 256);
  Buffer<float> in(input.size()), gate(values), up(values),
      scratch(slots * 2048);
  Buffer<std::int32_t> index(slots);
  Check(hipMemcpy(in.ptr, input.data(), input.size() * sizeof(float),
                  hipMemcpyHostToDevice));
  Check(hipMemcpy(index.ptr, ids.data(), slots * sizeof(ids[0]),
                  hipMemcpyHostToDevice));
  const auto project = [&](unsigned first, unsigned n) {
    if (!Qwen4RoutedIq4Prefill(weights, weights + expert_bytes,
                               in.ptr + first * 2048, index.ptr + first * 8,
                               gate.ptr + first * 4096, up.ptr + first * 4096,
                               n, scratch.ptr, slots * 2048 * sizeof(float),
                               nullptr))
      throw std::runtime_error("split prefill launch failed");
  };
  std::array<std::vector<float>, 2> full{std::vector<float>(values),
                                         std::vector<float>(values)};
  project(0, tokens);
  Check(hipMemcpy(full[0].data(), gate.ptr, values * sizeof(float),
                  hipMemcpyDeviceToHost));
  Check(hipMemcpy(full[1].data(), up.ptr, values * sizeof(float),
                  hipMemcpyDeviceToHost));
  for (float* ptr : {gate.ptr, up.ptr})
    Check(hipMemset(ptr, 0xff, values * sizeof(float)));
  project(0, split);
  project(split, tokens - split);
  std::vector<float> part(values);
  for (unsigned side = 0; side < 2; ++side) {
    Check(hipMemcpy(part.data(), side ? up.ptr : gate.ptr,
                    values * sizeof(float), hipMemcpyDeviceToHost));
    if (std::memcmp(part.data(), full[side].data(), values * sizeof(float)))
      throw std::runtime_error("512-token split changed an IQ4_XS projection");
  }
}
}  // namespace

int main() {
  try {
    std::vector<unsigned char> data(257 * expert_bytes);
    for (size_t e = 0; e < 257; ++e)
      for (size_t row = 0; row < 512; ++row) {
        auto* block = data.data() + e * expert_bytes + row * 8 * 136;
        block[1] = 0x3c;  // binary16 1.0
        block[2] = 2;
        block[4] = 1;  // group zero has scale 33 - 32
        block[8] = (e + row) % 16;
      }
    Buffer<unsigned char> weights(data.size());
    Check(hipMemcpy(weights.ptr, data.data(), data.size(),
                    hipMemcpyHostToDevice));
    for (unsigned n : {127, 128, 129, 511, 512, 513, 2047, 2048, 2049, 2050,
                       2051, 2052, 2053, 4101})
      Run(weights.ptr, n, false);
    Run(weights.ptr, 2053, true);
    for (unsigned n :
         {1, 4, 5, 127, 128, 511, 512, 513, 2048, 2049, 2053, 4101})
      Run(weights.ptr, n, false, true);
    Run(weights.ptr, 2053, true, true);
    CheckPrefillSplit(weights.ptr);
    for (unsigned rows : {9, 12, 15, 16, 17, 24, 31, 32, 33, 63, 64})
      CheckDecode(weights.ptr, rows);
    for (unsigned rows :
         {15, 16, 17, 31, 32, 33, 63, 64, 65, 127, 128, 129, 136})
      CheckFused(weights.ptr, rows);
    return 0;
  } catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}

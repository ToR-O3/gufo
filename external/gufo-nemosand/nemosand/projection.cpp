#include "nemosand/projection.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <gufo/ext/experimental/device_error.hpp>
#include <gufo/ext/experimental/managed_alloc.hpp>
#include <stdexcept>
#include <string_view>
#include <vector>

#include "hip/nemochonk_kernels.hpp"
#include "nemosand/projection_math.hpp"

namespace nemosand {

namespace projection {
void ApplyGate(hipStream_t stream, float* streams, const float* kv,
               const float* gate, const float* alpha, const float* tau,
               float* applied, float eps, int rows);
}  // namespace projection

namespace {
using namespace projection;
namespace hipk = gufo::models::nemochonk::hipk;

static_assert(std::endian::native == std::endian::little);
static_assert(sizeof(_Float16) == 2 && sizeof(__half) == 2);
constexpr int kWeightStride = hipk::Q8RowStride(kInput);
constexpr int kScales = kInput / kGroup;
constexpr int kGate = 3 * kEmbedding;

// A single device allocation. Every array starts on a 256-byte boundary.
struct Layout {
  std::int8_t qs[kOutput * kWeightStride];
  __half scales[kOutput * kScales];
  float gate[kGate];
  float input[kRows * kInput];
  float kv[kRows * kOutput];
  float alpha[kRows];
  float tau[kRows];
  float applied[kRows];
};

void Check(hipError_t status, std::string_view what) {
  if (status != hipSuccess)
    throw gufo::hip::DeviceError(
        "NemoSand: " + std::string(what) + ": " + hipGetErrorString(status),
        gufo::hip::IsDeviceLoss(status));
}

std::ifstream Open(const std::filesystem::path& path, std::streamoff bytes) {
  std::ifstream in(path, std::ios::binary | std::ios::ate);
  if (!in)
    throw std::runtime_error("NemoSand: cannot open " + path.string());
  const std::streamoff actual = in.tellg();
  if (actual != bytes)
    throw std::runtime_error("NemoSand: " + path.string() + ": expected " +
                             std::to_string(bytes) + " bytes, got " +
                             std::to_string(actual));
  in.seekg(0);
  return in;
}

// Stream the 144 MiB adapter in small chunks, writing directly to the
// separate row-padded int8 and dense F16 arrays read by NemoChonk's GEMV.
void Upload(Layout* dst, const std::filesystem::path& dir) {
  static_assert(kInput % kGroup == 0);
  auto gates =
      Open(dir / "adapter_m4mx_slot0_gate_f32.bin", kGate * sizeof(float));
  auto weights = Open(dir / "adapter_m4mx_slot0_kv_f16.bin",
                      kFileRows * kInput * sizeof(_Float16));
  std::array<float, kGate> gate;
  if (!gates.read(reinterpret_cast<char*>(gate.data()), sizeof(gate)))
    throw std::runtime_error("NemoSand: short read in slot 0 gate");
  for (float value : gate)
    if (!std::isfinite(value))
      throw std::invalid_argument("NemoSand: non-finite slot 0 gate");
  Check(hipMemcpy(dst->gate, gate.data(), sizeof(gate), hipMemcpyHostToDevice),
        "upload gate");

  std::vector<_Float16> raw(kChunk * kInput), d(kChunk * kScales);
  std::vector<std::int8_t> q(kChunk * kWeightStride);
  for (int file_row = 0; file_row < kFileRows; file_row += kChunk) {
    if (!weights.read(reinterpret_cast<char*>(raw.data()),
                      kChunk * kInput * sizeof(_Float16)))
      throw std::runtime_error("NemoSand: short read in slot 0 Wkv");
    const int start =
        PackChunk(file_row, raw.data(), kWeightStride, q.data(), d.data());
    if (start < 0)
      continue;
    Check(hipMemcpy(dst->qs + start * kWeightStride, q.data(), q.size(),
                    hipMemcpyHostToDevice),
          "upload Wkv values");
    Check(hipMemcpy(dst->scales + start * kScales, d.data(),
                    d.size() * sizeof(_Float16), hipMemcpyHostToDevice),
          "upload Wkv scales");
  }
}
}  // namespace

std::size_t Projection::DeviceBytes() noexcept {
  return sizeof(Layout);
}

Projection::Projection(const std::string& adapter_dir, float rms_eps)
    : eps_(rms_eps) {
  if (!(eps_ > 0 && std::isfinite(eps_)))
    throw std::invalid_argument("NemoSand: invalid RMS epsilon");
  void* p = nullptr;
  const auto status = gufo::hip::AllocateDevice(&p, DeviceBytes());
  if (status != hipSuccess) {
    std::string detail =
        "allocate projection (" + std::to_string(DeviceBytes()) + " bytes)";
    std::size_t available = 0, total = 0;
    if (hipMemGetInfo(&available, &total) == hipSuccess)
      detail += ", free device heap " + std::to_string(available) + " bytes";
    Check(status, detail);
  }
  device_.reset(p);
  Upload(static_cast<Layout*>(p), adapter_dir);
}

const float* Projection::Inject(hipStream_t stream, float* streams,
                                std::span<const float> input,
                                std::span<const float> alpha,
                                std::span<const float> tau,
                                float* host_amounts) {
  if (!streams || alpha.empty() || alpha.size() > kRows ||
      input.size() != alpha.size() * kInput || tau.size() != alpha.size())
    throw std::invalid_argument("NemoSand: invalid projection shape");
  const int rows = static_cast<int>(alpha.size());
  for (int row = 0; row < rows; ++row)
    if (!std::isfinite(alpha[row]) || !std::isfinite(tau[row]) ||
        alpha[row] < 0 || tau[row] < 0)
      throw std::invalid_argument("NemoSand: invalid row alpha or tau");
  auto* b = static_cast<Layout*>(device_.get());
  const hipk::Q8Matrix w{b->qs, b->scales, kOutput, kInput, kWeightStride};
  const auto copy = [stream](float* dst, std::span<const float> src) {
    Check(hipMemcpyAsync(dst, src.data(), src.size_bytes(),
                         hipMemcpyHostToDevice, stream),
          "copy projection input");
  };
  try {
    copy(b->input, input);
    copy(b->alpha, alpha);
    copy(b->tau, tau);
    // Project only contiguous runs of enabled rows, preserving physical order.
    for (int row = 0; row < rows;) {
      if (alpha[row] == 0) {
        ++row;
        continue;
      }
      const int first = row;
      while (row < rows && alpha[row] > 0)
        ++row;
      hipk::GemvQ8(stream, w, b->input + first * kInput, kInput,
                   b->kv + first * kOutput, kOutput, row - first,
                   hipk::Epilogue::kStore);
      Check(hipGetLastError(), "Wkv GEMV");
    }
    projection::ApplyGate(stream, streams, b->kv, b->gate, b->alpha, b->tau,
                          b->applied, eps_, rows);
    Check(hipGetLastError(), "apply gate");
    if (host_amounts)
      Check(hipMemcpyAsync(host_amounts, b->applied, alpha.size_bytes(),
                           hipMemcpyDeviceToHost, stream),
            "gate diagnostics");
  } catch (...) {
    // DMA can already reference the caller's spans on a later launch error.
    Check(hipStreamSynchronize(stream), "drain failed injection");
    throw;
  }
  Check(hipStreamSynchronize(stream), "finish injection");
  return b->applied;
}

}  // namespace nemosand

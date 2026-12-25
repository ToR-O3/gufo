#pragma once

#include <hip/hip_runtime.h>

#include <cstddef>
#include <memory>
#include <span>
#include <string>

namespace nemosand {

// One instance per engine. The engine lock protects its shared scratch.
// No per-session device allocation and no outstanding DMA on return.
class Projection {
public:
  Projection(const std::string& adapter_dir, float rms_eps);
  [[nodiscard]] static std::size_t DeviceBytes() noexcept;

  // streams: device [rows,3,3072]. input: host [rows,6144]. alpha and tau:
  // host [rows]. An inactive row has alpha == 0 and never touches Wkv.
  // Returns the device gate amounts, valid until the next call.
  [[nodiscard]] const float* Inject(hipStream_t stream, float* streams,
                                    std::span<const float> input,
                                    std::span<const float> alpha,
                                    std::span<const float> tau,
                                    float* host_amounts);

private:
  struct Free {
    void operator()(void* p) const noexcept { (void)hipFree(p); }
  };
  std::unique_ptr<void, Free> device_;
  float eps_;
};

}  // namespace nemosand

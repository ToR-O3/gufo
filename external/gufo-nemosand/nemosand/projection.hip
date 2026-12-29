#include <hip/hip_runtime.h>

#include "nemosand/projection_math.hpp"

namespace nemosand::projection {
namespace {

constexpr int kThreads = 256;

// The tree is fixed across prefill splits, lanes and verification batches.
// Barrier before reuse ensures every thread has read the preceding sum.
__device__ float Sum(float local, float* shared) {
  const int lane = threadIdx.x;
  __syncthreads();
  shared[lane] = local;
  __syncthreads();
  for (int stride = kThreads / 2; stride; stride /= 2) {
    if (lane < stride)
      shared[lane] += shared[lane + stride];
    __syncthreads();
  }
  return shared[0];
}

__global__ void GateKernel(float* streams, const float* kv, const float* gate,
                           const float* alpha, const float* tau, float* applied,
                           float eps) {
  const int row = blockIdx.x;
  const int lane = threadIdx.x;
  __shared__ float partial[kThreads];
  const auto sum = [&](float v) { return Sum(v, partial); };
  const float a = GateRow<kThreads>(row, lane, streams, kv, gate, alpha[row],
                                    tau[row], eps, sum);
  if (lane == 0)
    applied[row] = a;
}

}  // namespace

void ApplyGate(hipStream_t stream, float* streams, const float* kv,
               const float* gate, const float* alpha, const float* tau,
               float* applied, float eps, int rows) {
  GateKernel<<<rows, kThreads, 0, stream>>>(streams, kv, gate, alpha, tau,
                                            applied, eps);
}

}  // namespace nemosand::projection

#include <hip/hip_fp16.h>
#include <hip/hip_runtime.h>

#include <algorithm>
#include <cstddef>

#include "kernel.hpp"

namespace {
struct Block {
  __half d;
  std::uint16_t high;
  std::uint8_t low[4];
  std::uint8_t packed[128];
};
static_assert(sizeof(Block) == 136);
__device__ constexpr float values[16] = {
    -127, -104, -83, -65, -49, -35, -22, -10, 1, 13, 25, 38, 53, 69, 89, 113};

// IQ4_XS has one signed six-bit scale per group of 32 weights.
__device__ float Scale(const Block& block, unsigned group) {
  const unsigned lo = (block.low[group / 2] >> (4 * (group % 2))) & 15U;
  const unsigned hi = (block.high >> (2 * group)) & 3U;
  return __half2float(block.d) * (static_cast<int>(lo | (hi << 4)) - 32);
}

__device__ __forceinline__ float Accumulate(float sum, float scale,
                                            unsigned code, float low,
                                            float high) {
  return sum + scale * (values[code & 15] * low + values[code >> 4] * high);
}

// The engine compiles SwigluKernel with fast math on gfx1151. Use
// the same product order and native reciprocal without changing the
// compilation flags of the FP32 dot products.
__device__ __forceinline__ float DecodeSwiglu(float gate, float up) {
  float product = gate * up;
  asm volatile("" : "+v"(product));
  return product * __builtin_amdgcn_rcpf(1.0f + __expf(-gate));
}

// Keep the scalar path for decode and the tokens whose gate output held the
// map.
template<bool Fused = false>
__device__ __forceinline__ void ProjectSlot(const Block* gate, const Block* up,
                                            const float* input, float* gate_out,
                                            float* up_out, unsigned expert,
                                            unsigned row, unsigned slot) {
  const unsigned lane = threadIdx.x % 32;
  const unsigned offset = (expert * 512 + row) * 8;
  float g = 0, u = 0;
  for (unsigned block = 0; block < 8; ++block) {
    const Block& gw = gate[offset + block];
    const Block& uw = up[offset + block];
#pragma unroll
    for (unsigned pair = 0; pair < 4; ++pair) {
      const unsigned group = pair * 2 + lane / 16;
      const unsigned packed = pair * 32 + lane;
      const float* x =
          input + (slot / 8) * 2048 + block * 256 + group * 32 + lane % 16;
      g = Accumulate(g, Scale(gw, group), gw.packed[packed], x[0], x[16]);
      u = Accumulate(u, Scale(uw, group), uw.packed[packed], x[0], x[16]);
    }
  }
  for (unsigned distance = 16; distance; distance /= 2) {
    g += __shfl_down(g, distance, 32);
    u += __shfl_down(u, distance, 32);
  }
  if (lane == 0) {
    if constexpr (Fused) {
      // Match the two FP32 projections followed by SwigluKernel.
      asm volatile("" : "+v"(g), "+v"(u));
      gate_out[slot * 512 + row] = DecodeSwiglu(g, u);
    } else {
      gate_out[slot * 512 + row] = g;
      up_out[slot * 512 + row] = u;
    }
  }
}

template<unsigned TileTokens, unsigned LeadingTokens, bool Fused = false>
__global__ void GateUp(const Block* gate, const Block* up, const float* input,
                       const std::int32_t* ids, float* gate_out, float* up_out,
                       unsigned tokens) {
  const unsigned row = blockIdx.x * 4 + threadIdx.x / 32;
  const unsigned token =
      (blockIdx.z / LeadingTokens) * TileTokens + blockIdx.z % LeadingTokens;
  if (token >= tokens)
    return;
  const unsigned slot = token * 8 + blockIdx.y;
  const unsigned expert = ids[slot];
  if (expert >= 256) {
    if (threadIdx.x % 32 == 0) {
      gate_out[slot * 512 + row] = 0;
      if constexpr (!Fused)
        up_out[slot * 512 + row] = 0;
    }
    return;
  }
  ProjectSlot<Fused>(gate, up, input, gate_out, up_out, expert, row, slot);
}

constexpr unsigned kTileTokens = 2048;
constexpr unsigned kLeadingTokens = 4;
constexpr unsigned kBatch = 12;
constexpr unsigned kRoutesPerRow = 6;
constexpr unsigned kLanesPerRow = 8;
constexpr unsigned kExperts = 256;
constexpr unsigned kThreads = 128;
constexpr unsigned kRowsPerBlock =
    kThreads / (kLanesPerRow * (kBatch / kRoutesPerRow));
static_assert(kLanesPerRow * 4 == 32 && kBatch % kRoutesPerRow == 0 &&
              512 % kRowsPerBlock == 0);

// The leading four tokens are projected last. Until that launch their gate
// output is free for this tile's route map. The other tokens only write to
// their own slots. All three launches use the caller's stream.
template<unsigned Routes = kBatch>
constexpr unsigned MaxGroups(unsigned slots) {
  // Rounding each expert's count up to a group wastes at most Routes - 1
  // entries per bucket, including the bucket for unassigned routes.
  return std::min(slots, (slots + (kExperts + 1) * (Routes - 1)) / Routes);
}
template<unsigned Routes>
struct Group {
  std::uint16_t expert, count, slots[Routes];
};
template<unsigned Routes>
struct RouteMap {
  unsigned count;
  __device__ Group<Routes>* Groups() {
    return reinterpret_cast<Group<Routes>*>(this + 1);
  }
};
static_assert(kTileTokens * 8 <= UINT16_MAX + 1U);
template<unsigned Routes>
constexpr std::size_t MapBytes(unsigned slots) {
  return sizeof(RouteMap<Routes>) +
         MaxGroups<Routes>(slots) * sizeof(Group<Routes>);
}
static_assert(MapBytes<kBatch>(8 * (kTileTokens - kLeadingTokens)) <=
              kLeadingTokens * 8 * 512 * sizeof(float));
static_assert(alignof(RouteMap<kBatch>) <= alignof(float));

template<unsigned Routes = kBatch>
__device__ RouteMap<Routes>* Map(float* gate_out, unsigned tile) {
  return reinterpret_cast<RouteMap<Routes>*>(
      gate_out + std::size_t{tile} * kTileTokens * 8 * 512);
}

template<unsigned Routes = kBatch, unsigned Skip = kLeadingTokens>
__global__ void GroupRoutes(const std::int32_t* ids, float* gate_out,
                            unsigned tokens,
                            RouteMap<Routes>* scratch = nullptr) {
  __shared__ unsigned count[kExperts + 1], cursor[kExperts + 1],
      first[kExperts + 1];
  const unsigned tid = threadIdx.x;
  const unsigned base = blockIdx.x * kTileTokens * 8;
  const unsigned end = min(kTileTokens, tokens - blockIdx.x * kTileTokens) * 8;
  if (end <= 8 * Skip)
    return;
  auto* map = scratch ? scratch : Map<Routes>(gate_out, blockIdx.x);
  for (unsigned e = tid; e <= kExperts; e += blockDim.x) {
    cursor[e] = 0;
    count[e] = 0;
  }
  __syncthreads();
  for (unsigned i = 8 * Skip + tid; i < end; i += blockDim.x) {
    const unsigned e = min(static_cast<unsigned>(ids[base + i]), kExperts);
    atomicAdd(&count[e], 1U);
  }
  __syncthreads();
  if (tid == 0) {
    unsigned groups = 0;
    for (unsigned e = 0; e <= kExperts; ++e) {
      first[e] = groups;
      groups += (count[e] + Routes - 1) / Routes;
    }
    map->count = groups;
  }
  __syncthreads();
  for (unsigned e = tid; e <= kExperts; e += blockDim.x) {
    for (unsigned i = 0; i < count[e]; i += Routes) {
      auto& g = map->Groups()[first[e] + i / Routes];
      g.expert = e;
      g.count = min(count[e] - i, Routes);
    }
  }
  for (unsigned i = 8 * Skip + tid; i < end; i += blockDim.x) {
    const unsigned e = min(static_cast<unsigned>(ids[base + i]), kExperts);
    const unsigned pos = atomicAdd(&cursor[e], 1U);
    map->Groups()[first[e] + pos / Routes].slots[pos % Routes] = i;
  }
}

// Verify several sessions in one launch, retaining every slot's FP32
// arithmetic. Only weights and scales are shared between two input rows.
static_assert(alignof(RouteMap<2>) <= alignof(float));
static_assert(MapBytes<2>(64 * 8) <= 9 * 8 * 512 * sizeof(float));

__global__ void PairedGateUp(const Block* gate, const Block* up,
                             const float* input, RouteMap<2>* map,
                             float* output) {
  if (blockIdx.y >= map->count)
    return;
  const auto& group = map->Groups()[blockIdx.y];
  const unsigned row = blockIdx.x * 4 + threadIdx.x / 32;
  const unsigned lane = threadIdx.x % 32;
  const unsigned expert = group.expert;
  const unsigned a = group.slots[0];
  if (expert >= kExperts) {
    if (lane == 0) {
      output[a * 512 + row] = 0;
      if (group.count == 2)
        output[group.slots[1] * 512 + row] = 0;
    }
    return;
  }
  if (group.count == 1) {
    ProjectSlot<true>(gate, up, input, output, nullptr, expert, row, a);
    return;
  }
  const unsigned b = group.slots[1];
  const float* xa = input + (a / 8) * 2048;
  const float* xb = input + (b / 8) * 2048;
  const unsigned offset = (expert * 512 + row) * 8;
  float ga = 0, ua = 0, gb = 0, ub = 0;
  for (unsigned block = 0; block < 8; ++block) {
    const Block& gw = gate[offset + block];
    const Block& uw = up[offset + block];
#pragma unroll
    for (unsigned pair = 0; pair < 4; ++pair) {
      const unsigned scale_group = pair * 2 + lane / 16;
      const unsigned packed = pair * 32 + lane;
      const float gs = Scale(gw, scale_group), us = Scale(uw, scale_group);
      const unsigned gc = gw.packed[packed], uc = uw.packed[packed];
      const unsigned k = block * 256 + scale_group * 32 + lane % 16;
      ga = Accumulate(ga, gs, gc, xa[k], xa[k + 16]);
      ua = Accumulate(ua, us, uc, xa[k], xa[k + 16]);
      gb = Accumulate(gb, gs, gc, xb[k], xb[k + 16]);
      ub = Accumulate(ub, us, uc, xb[k], xb[k + 16]);
    }
  }
  for (unsigned distance = 16; distance; distance /= 2) {
    ga += __shfl_down(ga, distance, 32);
    ua += __shfl_down(ua, distance, 32);
    gb += __shfl_down(gb, distance, 32);
    ub += __shfl_down(ub, distance, 32);
  }
  if (lane == 0) {
    asm volatile("" : "+v"(ga), "+v"(ua));
    asm volatile("" : "+v"(gb), "+v"(ub));
    output[a * 512 + row] = DecodeSwiglu(ga, ua);
    output[b * 512 + row] = DecodeSwiglu(gb, ub);
  }
}

using FourFloats = float __attribute__((ext_vector_type(4)));
using FourCodes = std::uint8_t __attribute__((ext_vector_type(4)));

__device__ __forceinline__ FourFloats LoadFour(__amdgpu_buffer_rsrc_t input,
                                               unsigned byte_offset) {
  return __builtin_bit_cast(FourFloats, __builtin_amdgcn_raw_buffer_load_b128(
                                            input, byte_offset, 0, 0));
}

__global__ void GroupedGateUp(const Block* gate, const Block* up,
                              const float* input, float* gate_out,
                              float* up_out, unsigned tokens) {
  const unsigned tile = blockIdx.z;
  const unsigned tile_tokens = min(tokens - tile * kTileTokens, kTileTokens);
  if (tile_tokens <= kLeadingTokens)
    return;
  auto* map = Map(gate_out, tile);
  if (blockIdx.y >= map->count)
    return;
  const auto& group = map->Groups()[blockIdx.y];
  const unsigned row =
      blockIdx.x * kRowsPerBlock + (threadIdx.x / kLanesPerRow) % kRowsPerBlock;
  const unsigned first =
      threadIdx.x / (kLanesPerRow * kRowsPerBlock) * kRoutesPerRow;
  if (first >= group.count)
    return;
  const unsigned count = min(kRoutesPerRow, unsigned(group.count) - first);
  unsigned slots[kRoutesPerRow];
#pragma unroll
  for (unsigned j = 0; j < kRoutesPerRow; ++j)
    slots[j] = group.slots[first + min(j, count - 1)];

  const auto token_base = std::size_t{tile} * kTileTokens;
  gate_out += token_base * 8 * 512;
  up_out += token_base * 8 * 512;
  const unsigned lane = threadIdx.x % kLanesPerRow;
  if (group.expert >= kExperts) {
    if (lane == 0) {
      for (unsigned j = 0; j < count; ++j) {
        gate_out[slots[j] * 512 + row] = 0;
        up_out[slots[j] * 512 + row] = 0;
      }
    }
    return;
  }

  // Each of eight lanes owns four consecutive columns of the original
  // 32-lane dot product. A bounded AMD buffer read fetches all four floats
  // with one instruction, using a byte offset relative to this input tile.
  constexpr unsigned raw_buffer_format = 0x31004000;  // gfx1151 raw buffer SRD
  auto input_buffer = __builtin_amdgcn_make_buffer_rsrc(
      const_cast<float*>(input + token_base * 2048), (short)0,
      tile_tokens * 2048 * sizeof(float), raw_buffer_format);
  float gate_sum[kRoutesPerRow][4]{}, up_sum[kRoutesPerRow][4]{};
  const unsigned offset = (unsigned(group.expert) * 512 + row) * 8;
  for (unsigned block = 0; block < 8; ++block) {
    const Block& gw = gate[offset + block];
    const Block& uw = up[offset + block];
#pragma unroll 1
    for (unsigned pair = 0; pair < 4; ++pair) {
      const unsigned column = lane * 4;
      const unsigned scale_group = pair * 2 + column / 16;
      const unsigned packed = pair * 32 + column;
      FourCodes gc, uc;
      __builtin_memcpy(&gc, &gw.packed[packed], sizeof(gc));
      __builtin_memcpy(&uc, &uw.packed[packed], sizeof(uc));
      const float gs = Scale(gw, scale_group), us = Scale(uw, scale_group);
      const unsigned k = block * 256 + scale_group * 32 + column % 16;
#pragma unroll
      for (unsigned j = 0; j < kRoutesPerRow; ++j) {
        const unsigned byte_offset =
            ((slots[j] / 8) * 2048 + k) * sizeof(float);
        const auto low = LoadFour(input_buffer, byte_offset);
        const auto high =
            LoadFour(input_buffer, byte_offset + 16 * sizeof(float));
#pragma unroll
        for (unsigned c = 0; c < 4; ++c) {
          gate_sum[j][c] =
              Accumulate(gate_sum[j][c], gs, gc[c], low[c], high[c]);
          up_sum[j][c] = Accumulate(up_sum[j][c], us, uc[c], low[c], high[c]);
        }
      }
    }
  }
  // Preserve the scalar FP32 reduction tree. Distances 16, 8 and 4 cross
  // physical lanes. Distances 2 and 1 combine components in lane zero.
#pragma unroll
  for (unsigned j = 0; j < kRoutesPerRow; ++j) {
#pragma unroll
    for (unsigned c = 0; c < 4; ++c) {
      for (unsigned distance = kLanesPerRow / 2; distance; distance /= 2) {
        gate_sum[j][c] += __shfl_down(gate_sum[j][c], distance, kLanesPerRow);
        up_sum[j][c] += __shfl_down(up_sum[j][c], distance, kLanesPerRow);
      }
    }
    if (lane == 0 && j < count) {
      const auto& g = gate_sum[j];
      const auto& u = up_sum[j];
      gate_out[slots[j] * 512 + row] = (g[0] + g[2]) + (g[1] + g[3]);
      up_out[slots[j] * 512 + row] = (u[0] + u[2]) + (u[1] + u[3]);
    }
  }
}
namespace matrix {
constexpr unsigned kBatch = 64;
constexpr unsigned kThreads = 256;
using PackedWords = int __attribute__((ext_vector_type(4)));

using HalfFragment = _Float16 __attribute__((ext_vector_type(16)));
using FloatFragment = float __attribute__((ext_vector_type(8)));
// Each 32-column IQ4 scale covers two K16 WMMA operations. Store two
// exactly representable integer digits per input on a per-token power-of-two
// grid.
struct alignas(16) PackedRow {
  _Float16 digits[64][2][2][16];
  float step;
};
__global__ void PackRows(const float* input, PackedRow* packed) {
  const unsigned token = blockIdx.x, tid = threadIdx.x;
  __shared__ float peaks[8];
  __shared__ int invalid;
  if (tid == 0)
    invalid = 0;
  __syncthreads();
  float peak = 0;
  float a[8];
#pragma unroll
  for (unsigned i = 0; i < 8; ++i) {
    a[i] = input[token * 2048 + i * 256 + tid];
    peak = fmaxf(peak, fabsf(a[i]));
    if (!isfinite(a[i]))
      atomicOr(&invalid, 1);
  }
  for (unsigned k = 16; k; k /= 2)
    peak = fmaxf(peak, __shfl_xor(peak, k, 32));
  if ((tid % 32) == 0)
    peaks[tid / 32] = peak;
  __syncthreads();
  peak = peaks[tid % 8];
  for (unsigned k = 4; k; k /= 2)
    peak = fmaxf(peak, __shfl_xor(peak, k, 8));
  const unsigned exp = __float_as_uint(peak) >> 23;
  // Extreme or nonfinite inputs take the existing FP32 projection for this
  // token.
  const bool unsafe = invalid || peak > 65504.0f || (peak != 0 && exp < 26);
  const unsigned power = exp > 22 && !unsafe ? exp - 20 : 127;
  const float inv = __uint_as_float((254 - power) << 23);
  auto& row = packed[token];
  if (tid == 0)
    row.step = unsafe ? 0 : __uint_as_float(power << 23);
#pragma unroll
  for (unsigned i = 0; i < 8; ++i) {
    const auto q = unsafe ? 0 : __float2int_rn(a[i] * inv);
    const int upper = (q + 1024) >> 11, lower = q - upper * 2048;
    const unsigned k = i * 8 + tid / 32;
    row.digits[k][(tid / 16) % 2][0][tid % 16] = static_cast<_Float16>(lower);
    row.digits[k][(tid / 16) % 2][1][tid % 16] = static_cast<_Float16>(upper);
  }
}
// Four codebook entries become four exact FP16 integers. The byte tables
// are the gfx1151 IQ4 decoder used by the fork's F16 prefill kernels.
__device__ __forceinline__ void DecodeFour(unsigned raw, unsigned shift,
                                           HalfFragment& output, unsigned pos) {
  const unsigned n = (raw >> shift) & 0x0f0f0f0fu, index = n & 0x07070707u;
  const unsigned mask = ((n >> 3) & 0x01010101u) * 255;
  const unsigned low0 = __builtin_amdgcn_perm(0x00806020U, 0x103080f0U, index);
  const unsigned low1 = __builtin_amdgcn_perm(0x109050a0U, 0xc0408000U, index);
  const unsigned high0 = __builtin_amdgcn_perm(0xc9cdd0d2U, 0xd4d5d6d7U, index);
  const unsigned high1 = __builtin_amdgcn_perm(0x57555452U, 0x504e4a3cU, index);
  const unsigned low = (low0 & ~mask) | (low1 & mask),
                 high = (high0 & ~mask) | (high1 & mask);
  const unsigned a = __builtin_amdgcn_perm(high, low, 0x05010400u);
  const unsigned b = __builtin_amdgcn_perm(high, low, 0x07030602u);
  output[pos] = __builtin_bit_cast(_Float16, static_cast<unsigned short>(a));
  output[pos + 1] =
      __builtin_bit_cast(_Float16, static_cast<unsigned short>(a >> 16));
  output[pos + 2] =
      __builtin_bit_cast(_Float16, static_cast<unsigned short>(b));
  output[pos + 3] =
      __builtin_bit_cast(_Float16, static_cast<unsigned short>(b >> 16));
}
__global__ void MatrixGateUp(const Block* gate, const Block* up,
                             const float* input, const PackedRow* packed,
                             RouteMap<kBatch>* map, float* gate_out,
                             float* up_out) {
  constexpr unsigned panels = kBatch / 16;
  // Each wave computes eight gate and eight up rows for up to 16 routed slots
  // per panel.
  const unsigned wave = threadIdx.x / 32, lane = threadIdx.x % 32,
                 c = lane % 16;
  const unsigned base = (blockIdx.x * (kThreads / 32) + wave) * 8;
  if (blockIdx.y >= map->count)
    return;
  const auto& group = map->Groups()[blockIdx.y];
  const unsigned count = group.count, expert = group.expert;
  const auto slot_for = [&](unsigned j) {
    return unsigned(group.slots[min(j, count - 1)]);
  };
  float* dst = c < 8 ? gate_out : up_out;
  const unsigned r = base + c % 8;
  const unsigned used_panels = (count + 15) / 16;
  if (expert >= kExperts) {
    for (unsigned t = 0; t < used_panels; ++t)
      for (unsigned j = 0; j < 8; ++j) {
        const unsigned i = t * 16 + j * 2 + lane / 16;
        if (i < count)
          dst[slot_for(i) * 512 + r] = 0;
      }
    return;
  }
  const Block* w = (c < 8 ? gate : up) + (expert * 512 + r) * 8;
  const PackedRow* x[panels];
#pragma unroll
  for (unsigned t = 0; t < panels; ++t)
    x[t] = packed + slot_for(t * 16 + c) / 8;
  float out[panels][8]{};
  for (unsigned block = 0; block < 8; ++block) {
    const Block& b = w[block];
#pragma unroll 1
    for (unsigned k = 0; k < 8; ++k) {
      const float scale = Scale(b, k);
      PackedWords words;
      HalfFragment lo, hi;
      __builtin_memcpy(&words, b.packed + 16 * k, 16);
#pragma unroll
      for (unsigned i = 0; i < 4; ++i) {
        DecodeFour(words[i], 0, lo, 4 * i);
        DecodeFour(words[i], 4, hi, 4 * i);
      }
#pragma unroll
      for (unsigned t = 0; t < panels; ++t) {
        if (t >= used_panels)
          break;
        FloatFragment z[2];
#pragma unroll
        for (unsigned h = 0; h < 2; ++h) {
          HalfFragment x0, x1;
          __builtin_memcpy(&x0, x[t]->digits[block * 8 + k][0][h], 32);
          __builtin_memcpy(&x1, x[t]->digits[block * 8 + k][1][h], 32);
          // Each digit dot is integral and bounded below 2^24. Restore the
          // integer before applying the IQ4 block scale in FP32.
          FloatFragment y0 = __builtin_amdgcn_wmma_f32_16x16x16_f16_w32(
              x0, lo, FloatFragment{});
          FloatFragment y1 =
              __builtin_amdgcn_wmma_f32_16x16x16_f16_w32(x1, hi, y0);
#pragma unroll
          for (unsigned j = 0; j < 8; ++j)
            z[h][j] = rintf(y1[j]);
        }
#pragma unroll
        for (unsigned j = 0; j < 8; ++j) {
          const float dot = fmaf(z[1][j], 2048.0f, z[0][j]);
          out[t][j] = fmaf(dot, scale, out[t][j]);
        }
      }
    }
  }
  for (unsigned t = 0; t < panels; ++t) {
    if (t >= used_panels)
      break;
    const float step = x[t]->step;
    const unsigned exceptional = static_cast<unsigned>(
        __ballot(step == 0 && lane < 16 && t * 16 + lane < count));
#pragma unroll
    for (unsigned j = 0; j < 8; ++j) {
      const unsigned col = 2 * j + lane / 16, idx = t * 16 + col;
      const float s = __shfl(step, col, 32);
      if (idx < count && s != 0)
        dst[slot_for(idx) * 512 + r] = out[t][j] * s;
    }
    unsigned mask = exceptional;
    while (mask) {
      const unsigned idx = t * 16 + __ffs(mask) - 1;
      for (unsigned j = 0; j < 8; ++j)
        ProjectSlot(gate, up, input, gate_out, up_out, expert, base + j,
                    slot_for(idx));
      mask &= mask - 1;
    }
  }
}
constexpr unsigned kFusedScratchVectors = (2 * 4 + 1) * (128 + 1);

// Compute one expert's gate/up projections and SwiGLU, preserving K16
// accumulation order and writing FP16 results in the original slot order.
template<unsigned width, unsigned groups>
__device__ __forceinline__ void FusedGateTile(
    const Block* gate, const Block* up, const _Float16* input, unsigned expert,
    unsigned first, unsigned count, uint4* scratch,
    const std::int32_t* token_rows, const std::int32_t* slot_rows,
    _Float16* output) {
  const unsigned tid = threadIdx.x, lane = tid % 32, c = lane % 16;
  const unsigned col = blockIdx.x * 64 + (tid / 32) * 8;
  const Block* weights = (c < 8 ? gate : up) + (expert * 512 + col + c % 8) * 8;
  constexpr unsigned fetches = (width * groups * 4 + 255) / 256;
  const _Float16* row[fetches];
#pragma unroll
  for (unsigned i = 0; i < fetches; ++i) {
    const unsigned piece = tid + 256 * i, local = piece / (groups * 4);
    const int token = local < count ? token_rows[first + local] : -1;
    row[i] = token < 0 ? nullptr
                       : input + static_cast<std::size_t>(token) * 2048 +
                             (piece % (groups * 4)) * 8;
  }
  // Reuse the activation LDS for coalesced FP16 output once K is complete.
  static_assert((groups * 4 + 1) * (width + 1) <= kFusedScratchVectors);
  auto* staged = reinterpret_cast<uint4(*)[width + 1]>(scratch);
  constexpr unsigned pair_stride =
      66;  // 64 channels plus two halves of padding.
  static_assert((groups * 4 + 1) * sizeof(*staged) >=
                width * pair_stride * sizeof(_Float16));
  FloatFragment accum[width / 16]{};
  for (unsigned sb = 0; sb < 8; ++sb) {
#pragma unroll 1
    for (unsigned stage = 0; stage < 8; stage += groups) {
#pragma unroll
      for (unsigned i = 0; i < fetches; ++i) {
        uint4 chunk{};
        if (row[i])
          __builtin_memcpy(&chunk, row[i] + sb * 256 + stage * 32,
                           sizeof(chunk));
        const unsigned piece = tid + 256 * i;
        if (piece < width * groups * 4)
          staged[piece % (groups * 4)][piece / (groups * 4)] = chunk;
      }
      __syncthreads();
#pragma unroll
      for (unsigned g = 0; g < groups; ++g) {
        const unsigned group = stage + g;
        const Block& b = weights[sb];
        PackedWords codes;
        __builtin_memcpy(&codes, b.packed + group * 16, 16);
        const float scale = Scale(b, group);
        // The WMMA reads one copy of each A row. Its partner lane expands
        // the other K16 fragment; both keep the original FP32-to-FP16 scale.
        const unsigned shift = 4 * ((lane / 16) ^ (c & 1));
        HalfFragment lo;
#pragma unroll
        for (unsigned j = 0; j < 4; ++j)
          DecodeFour(codes[j], shift, lo, j * 4);
        using Wide = float __attribute__((ext_vector_type(16)));
        lo = __builtin_convertvector(__builtin_convertvector(lo, Wide) * scale,
                                     HalfFragment);
        using Words = unsigned __attribute__((ext_vector_type(8)));
        Words own = __builtin_bit_cast(Words, lo), peer;
#pragma unroll
        for (unsigned j = 0; j < 8; ++j)
          peer[j] = __builtin_amdgcn_permlanex16(0, own[j], 0x76543210,
                                                 0xfedcba98, false, false);
        const HalfFragment hi = __builtin_bit_cast(HalfFragment, peer);

#pragma unroll
        for (unsigned panel = 0; panel < width / 16; ++panel) {
          if (panel * 16 >= count)
            break;
          uint4 x[4];
#pragma unroll
          for (unsigned j = 0; j < 4; ++j)
            x[j] = staged[g * 4 + j][panel * 16 + c];
          HalfFragment x0, x1;
          __builtin_memcpy(&x0, x, 32);
          __builtin_memcpy(&x1, x + 2, 32);
          accum[panel] =
              __builtin_amdgcn_wmma_f32_16x16x16_f16_w32(lo, x0, accum[panel]);
          accum[panel] =
              __builtin_amdgcn_wmma_f32_16x16x16_f16_w32(hi, x1, accum[panel]);
        }
      }
      __syncthreads();
    }
  }
  auto* pairs = reinterpret_cast<_Float16*>(staged);
  for (unsigned panel = 0; panel < width / 16 && panel * 16 + c < count;
       ++panel) {
#pragma unroll
    for (unsigned j = 0; j < 4; ++j) {
      const float g = accum[panel][j], u = accum[panel][j + 4];
      float product = g * u;
      asm volatile("" : "+v"(product));
      const float value = product * (1.0f / (1.0f + expf(-g)));
      pairs[(panel * 16 + c) * pair_stride + (tid / 32) * 8 + 2 * j +
            lane / 16] = static_cast<_Float16>(value);
    }
  }
  __syncthreads();
  for (unsigned i = tid; i < count * 8; i += 256) {
    const unsigned r = i / 8, offset = (i % 8) * 8;
    const int slot = slot_rows[first + r];
    if (slot >= 0) {
      uint4 value;
      __builtin_memcpy(&value, pairs + r * pair_stride + offset, sizeof(value));
      __builtin_memcpy(output + static_cast<std::size_t>(slot) * 512 +
                           blockIdx.x * 64 + offset,
                       &value, sizeof(value));
    }
  }
}

__global__ __launch_bounds__(256) void FusedGateUp(
    const Block* gate, const Block* up, const _Float16* input,
    const std::int32_t* tiles, const std::int32_t* bounds,
    const std::int32_t* token_rows, const std::int32_t* slot_rows,
    _Float16* output) {
  // Both tile shapes use the same destination slots and the same 128-row
  // descriptors.
  __shared__ uint4 scratch[kFusedScratchVectors];
  const int tile = tiles[blockIdx.y];
  if (tile < 0)
    return;
  const unsigned expert = tile & 0xffff;
  const unsigned first = bounds[expert] + (tile >> 16) * 128u;
  if (first >= static_cast<unsigned>(bounds[expert + 1]))
    return;
  const unsigned count =
      min(128u, static_cast<unsigned>(bounds[expert + 1]) - first);
  // Buckets are padded to 16 rows, so this test also selects the last
  // 1-16 live rows of a multi-tile expert. All eight K32 groups of an
  // IQ4_XS superblock fit in the same shared memory for these short tiles.
  if (count <= 16) {
    FusedGateTile<16, 8>(gate, up, input, expert, first, count, scratch,
                         token_rows, slot_rows, output);
    return;
  }
  FusedGateTile<128, 2>(gate, up, input, expert, first, count, scratch,
                        token_rows, slot_rows, output);
}

}  // namespace matrix
}  // namespace

bool Qwen4RoutedIq4(const void* gate, const void* up, const float* input,
                    const std::int32_t* ids, float* gate_out, float* up_out,
                    std::uint32_t tokens, void* stream) {
  const auto hip_stream = static_cast<hipStream_t>(stream);
  const auto* g = static_cast<const Block*>(gate);
  const auto* u = static_cast<const Block*>(up);
  if (tokens < 128) {
    GateUp<1, 1><<<dim3(512 / 4, 8, tokens), 128, 0, hip_stream>>>(
        g, u, input, ids, gate_out, up_out, tokens);
    return hipGetLastError() == hipSuccess;
  }

  const unsigned tiles = 1 + (tokens - 1) / kTileTokens;
  GroupRoutes<<<tiles, 256, 0, hip_stream>>>(ids, gate_out, tokens);
  if (hipGetLastError() != hipSuccess)
    return false;
  const unsigned groups =
      MaxGroups((std::min(tokens, kTileTokens) - kLeadingTokens) * 8);
  GroupedGateUp<<<dim3(512 / kRowsPerBlock, groups, tiles), kThreads, 0,
                  hip_stream>>>(g, u, input, gate_out, up_out, tokens);
  if (hipGetLastError() != hipSuccess)
    return false;
  GateUp<kTileTokens, kLeadingTokens>
      <<<dim3(512 / 4, 8, tiles * kLeadingTokens), 128, 0, hip_stream>>>(
          g, u, input, ids, gate_out, up_out, tokens);
  return hipGetLastError() == hipSuccess;
}

bool Qwen4RoutedIq4GatedF32(const void* gate, const void* up, const float* input,
                            const std::int32_t* ids, float* output,
                            float* scratch, std::uint32_t tokens, void* stream) {
  if (!tokens)
    return true;
  if (tokens > 8 && tokens <= 64) {
    if (!scratch)
      return false;
    const auto s = static_cast<hipStream_t>(stream);
    auto* map = reinterpret_cast<RouteMap<2>*>(scratch);
    GroupRoutes<2, 0><<<1, 256, 0, s>>>(ids, nullptr, tokens, map);
    if (hipGetLastError() != hipSuccess)
      return false;
    PairedGateUp<<<dim3(512 / 4, MaxGroups<2>(tokens * 8)), 128, 0, s>>>(
        static_cast<const Block*>(gate), static_cast<const Block*>(up), input,
        map, output);
    return hipGetLastError() == hipSuccess;
  }
  GateUp<1, 1, true><<<dim3(512 / 4, 8, tokens), 128, 0,
                       static_cast<hipStream_t>(stream)>>>(
      static_cast<const Block*>(gate), static_cast<const Block*>(up), input, ids,
      output, scratch, tokens);
  return hipGetLastError() == hipSuccess;
}

bool Qwen4RoutedIq4Prefill(const void* gate, const void* up, const float* input,
                           const std::int32_t* ids, float* gate_out,
                           float* up_out, std::uint32_t tokens, void* scratch,
                           std::size_t bytes, void* stream) {
  const auto s = static_cast<hipStream_t>(stream);
  const auto* g = static_cast<const Block*>(gate);
  const auto* u = static_cast<const Block*>(up);
  if (!tokens)
    return true;
  auto* packed = static_cast<matrix::PackedRow*>(scratch);
  const unsigned capacity = std::min(tokens, kTileTokens);
  const size_t map_bytes = MapBytes<matrix::kBatch>(capacity * 8);
  if (!packed ||
      reinterpret_cast<std::uintptr_t>(scratch) % alignof(matrix::PackedRow) ||
      bytes < capacity * sizeof(matrix::PackedRow) + map_bytes)
    return false;
  auto* map = reinterpret_cast<RouteMap<matrix::kBatch>*>(packed + capacity);
  bool ok = true;
  for (std::size_t first = 0; first < tokens && ok; first += kTileTokens) {
    const unsigned n = std::min<std::size_t>(tokens - first, kTileTokens);
    const float* x = input + first * 2048;
    const auto* id = ids + first * 8;
    float* go = gate_out + first * 4096;
    float* uo = up_out + first * 4096;
    matrix::PackRows<<<n, 256, 0, s>>>(x, packed);
    ok = hipGetLastError() == hipSuccess;
    if (ok) {
      GroupRoutes<matrix::kBatch, 0><<<1, 256, 0, s>>>(id, nullptr, n, map);
      ok = hipGetLastError() == hipSuccess;
    }
    if (ok) {
      matrix::MatrixGateUp<<<dim3(512 / (matrix::kThreads / 32 * 8),
                                  MaxGroups<matrix::kBatch>(n * 8)),
                             matrix::kThreads, 0, s>>>(g, u, x, packed, map, go,
                                                       uo);
      ok = hipGetLastError() == hipSuccess;
    }
  }
  return ok;
}

bool Qwen4RoutedIq4GatedF16(const void* gate, const void* up, const void* input,
                            const std::int32_t* tiles, std::uint32_t tile_count,
                            const std::int32_t* bounds,
                            const std::int32_t* token_rows,
                            const std::int32_t* slot_rows, void* output,
                            void* stream) {
  if (tile_count == 0)
    return true;
  matrix::FusedGateUp<<<dim3(8, tile_count), 256, 0,
                        static_cast<hipStream_t>(stream)>>>(
      static_cast<const Block*>(gate), static_cast<const Block*>(up),
      static_cast<const _Float16*>(input), tiles, bounds, token_rows, slot_rows,
      static_cast<_Float16*>(output));
  return hipGetLastError() == hipSuccess;
}

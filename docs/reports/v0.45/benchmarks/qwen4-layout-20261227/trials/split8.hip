#include "qwen4exp_mmq_prelude.h"
namespace qwen4exp_mmq {
#include "qwen4exp_mmq.h"
#include "mmvq.hpp"
#include "unary.hpp"
#include "vecdotq.hpp"
#include "q8_planar.hpp"

// Each wave handles up to eight dense inputs for one weight row on gfx1151.
// `scatter` reduces the inputs' sums together and stores them from one lane
// each (same bits as reducing each sum on every lane and storing from lane 0).
// `planar` weights are a planar Q8_0 head (q8_planar.hpp).
template<int ncols_dst, bool has_gate, int token_waves = 1, bool ragged = false,
         bool scatter = false, bool planar = false>
__launch_bounds__(32 * token_waves, 1) static __global__
    void mul_mat_vec_q8(const void* __restrict__ weights,
                        const void* __restrict__ gate,
                        const block_q8_1* __restrict__ input,
                        float* __restrict__ output, const uint32_t ncols_x,
                        const uint32_t nrows_x, const uint32_t stride_col_y,
                        const uint32_t valid_tokens = ncols_dst) {
  constexpr int qi = QI8_0;
  constexpr int vdr = VDR_Q8_0_Q8_1_MMVQ;
  constexpr int blocks_per_iter = vdr * 32 / qi;
  const int lane = token_waves > 1 ? threadIdx.x % 32 : threadIdx.x;
  const int first_token = token_waves > 1 ? threadIdx.x / 32 * ncols_dst : 0;
  const int row = blockIdx.x;
  const int blocks_per_row = ncols_x / QK8_0;
  const int row_offset = row * blocks_per_row;
  const int kqs = vdr * (lane % (qi / vdr));
  float sum[ncols_dst] = {};
  float gate_sum[ncols_dst] = {};
  qwen4exp_q8p::Row planar_row{};
  // A planar head's scales sit apart from its codes: each lane loads its
  // next block's scale an iteration ahead, after the codes (loads complete
  // in order).
  std::uint16_t planar_next = 0;
  if constexpr (planar) {
    planar_row = qwen4exp_q8p::RowOf(weights, row, blocks_per_row);
    planar_next = qwen4exp_q8p::ScaleBits(
        planar_row, min(lane / (qi / vdr), blocks_per_row - 1));
  }
  // A planar head's loads leave room for several blocks in flight.
#pragma unroll(planar ? (ncols_dst == 2 ? 4 : ncols_dst <= 4 ? 8 : ncols_dst <= 6 ? 4 : 2) : 1)
  for (int kbx = lane / (qi / vdr); kbx < blocks_per_row;
       kbx += blocks_per_iter) {
    // A planar block's codes and scale, once for every input.
    int planar_v[vdr];
    half planar_d;
    if constexpr (planar) {
      qwen4exp_q8p::CodePair(planar_row, kbx, kqs, planar_v);
      planar_d = qwen4exp_q8p::Scale(planar_next);
      planar_next = qwen4exp_q8p::ScaleBits(
          planar_row, min(kbx + blocks_per_iter, blocks_per_row - 1));
    }
#pragma unroll
    for (int j = 0; j < ncols_dst; ++j) {
      // The last wave may contain fewer than eight inputs. Its inactive
      // columns reuse a valid row; their results are never stored.
      const int token =
          ragged ? min(first_token + j, int(valid_tokens) - 1) : first_token + j;
      if constexpr (planar) {
        static_assert(!has_gate);
        const block_q8_1* y = input + token * stride_col_y + kbx;
        int u[vdr];
#pragma unroll
        for (int i = 0; i < vdr; ++i)
          u[i] = get_int_b4(y->qs, kqs + i);
        // vec_dot_q8_0_q8_1 as it compiles: d0 * sumi, then one fma with
        // d1 into the sum, spelled out (uncontracted) so that unrolling
        // keeps it.
        int sumi = 0;
#pragma unroll
        for (int i = 0; i < vdr; ++i)
          sumi = ggml_hip_dp4a(planar_v[i], u[i], sumi);
        const float p =
            __fmul_rn(__half2float(planar_d), static_cast<float>(sumi));
        sum[j] = __builtin_fmaf(p, __low2float(y->ds), sum[j]);
      } else {
        sum[j] += vec_dot_q8_0_q8_1(
            weights, input + token * stride_col_y + kbx,
            row_offset + kbx, kqs);
      }
      if constexpr (has_gate) {
        gate_sum[j] += vec_dot_q8_0_q8_1(
            gate, input + token * stride_col_y + kbx, row_offset + kbx, kqs);
      }
    }
  }
  if constexpr (scatter) {
    static_assert(token_waves == 1 && !ragged);
    constexpr int shift = 5 - ScatterLevels(ncols_dst);
    // Both reductions run on the full wave; only the stores are per lane.
    float value = scatter_reduce_sum(sum, lane);
    float gate_value = 0.0f;
    if constexpr (has_gate)
      gate_value = scatter_reduce_sum(gate_sum, lane);
    const int token = lane >> shift;
    if ((lane & ((1 << shift) - 1)) == 0 && token < ncols_dst) {
      if constexpr (has_gate)
        value *= ggml_hip_op_silu_single(gate_value);
      output[token * nrows_x + row] = value;
    }
    return;
  }
#pragma unroll
  for (int j = 0; j < ncols_dst; ++j) {
    sum[j] = warp_reduce_sum<32>(sum[j]);
    if constexpr (has_gate)
      gate_sum[j] = warp_reduce_sum<32>(gate_sum[j]);
    if (lane == 0 && (token_waves == 1 || first_token + j < valid_tokens)) {
      float value = sum[j];
      if constexpr (has_gate)
        value *= ggml_hip_op_silu_single(gate_sum[j]);
      output[(first_token + j) * nrows_x + row] = value;
    }
  }
}

__device__ __forceinline__ float Q8Materialize(float v) {
  asm volatile("" : "+v"(v));
  return v;
}

// mul_mat_vec_q8 for one input (the draft block's 4-row HC inject at K 10240,
// and decode rows): a wave is a row's whole latency chain, so each lane
// loads `steps` of its blocks before the first product. The lane's
// blocks, products and order are the one-row kernel's, spelled out as it
// compiles them: d0 * sumi, then one fma with d1 into the sum.
template<int steps, bool planar = false>
__launch_bounds__(32, 1) static __global__
    void mul_mat_vec_q8_ahead(const void* __restrict__ weights,
                              const block_q8_1* __restrict__ input,
                              float* __restrict__ output,
                              const uint32_t ncols_x) {
  constexpr int qi = QI8_0;
  constexpr int vdr = VDR_Q8_0_Q8_1_MMVQ;
  constexpr int blocks_per_iter = vdr * 32 / qi;
  const int lane = threadIdx.x;
  const int row = blockIdx.x;
  const int blocks_per_row = ncols_x / QK8_0;
  const block_q8_0* bx =
      static_cast<const block_q8_0*>(weights) + row * blocks_per_row;
  const int kqs = vdr * (lane % (qi / vdr));
  qwen4exp_q8p::Row planar_row{};
  // A planar head's scales: an iteration ahead, as mul_mat_vec_q8 loads them.
  std::uint16_t planar_next[steps] = {};
  if constexpr (planar) {
    planar_row = qwen4exp_q8p::RowOf(weights, row, blocks_per_row);
#pragma unroll
    for (int s = 0; s < steps; ++s)
      planar_next[s] = qwen4exp_q8p::ScaleBits(
          planar_row,
          min(lane / (qi / vdr) + s * blocks_per_iter, blocks_per_row - 1));
  }
  float sum = 0.0f;
  for (int kb = lane / (qi / vdr); kb < blocks_per_row;
       kb += steps * blocks_per_iter) {
    int v[steps][vdr];
    int u[steps][vdr];
    half d0[steps];
    half d1[steps];
#pragma unroll
    for (int s = 0; s < steps; ++s) {
      if constexpr (planar) {
        const block_q8_1* y = input + kb + s * blocks_per_iter;
        qwen4exp_q8p::CodePair(planar_row, kb + s * blocks_per_iter, kqs,
                               v[s]);
        d0[s] = qwen4exp_q8p::Scale(planar_next[s]);
#pragma unroll
        for (int i = 0; i < vdr; ++i)
          u[s][i] = get_int_b4(y->qs, kqs + i);
        d1[s] = __low2half(y->ds);
      } else {
        const block_q8_0* w = bx + kb + s * blocks_per_iter;
        const block_q8_1* y = input + kb + s * blocks_per_iter;
#pragma unroll
        for (int i = 0; i < vdr; ++i) {
          v[s][i] = get_int_b2(w->qs, kqs + i);
          u[s][i] = get_int_b4(y->qs, kqs + i);
        }
        d0[s] = w->d;
        d1[s] = __low2half(y->ds);
      }
    }
    if constexpr (planar) {
#pragma unroll
      for (int s = 0; s < steps; ++s)
        planar_next[s] = qwen4exp_q8p::ScaleBits(
            planar_row, min(kb + (steps + s) * blocks_per_iter,
                            blocks_per_row - 1));
    }
#pragma unroll
    for (int s = 0; s < steps; ++s) {
      int sumi = 0;
#pragma unroll
      for (int i = 0; i < vdr; ++i)
        sumi = ggml_hip_dp4a(v[s][i], u[s][i], sumi);
      const float p =
          Q8Materialize(__half2float(d0[s]) * static_cast<float>(sumi));
      sum = Q8Materialize(__builtin_fmaf(p, __half2float(d1[s]), sum));
    }
  }
  sum = warp_reduce_sum<32>(sum);
  if (lane == 0)
    output[row] = sum;
}

template<int ncols_dst, bool has_gate, int token_waves = 1, bool ragged = false,
         bool scatter = false, bool planar = false, int steps=1>
__launch_bounds__(32 * token_waves, 1) static __global__
    void split8(const void* __restrict__ weights,
                        const void* __restrict__ gate,
                        const block_q8_1* __restrict__ input,
                        float* __restrict__ output, const uint32_t ncols_x,
                        const uint32_t nrows_x, const uint32_t stride_col_y,
                        const uint32_t valid_tokens = ncols_dst) {
  constexpr int qi = QI8_0;
  constexpr int vdr = VDR_Q8_0_Q8_1_MMVQ;
  constexpr int blocks_per_iter = vdr * 32 / qi;
  const int lane = token_waves > 1 ? threadIdx.x % 32 : threadIdx.x;
  const int first_token = token_waves > 1 ? threadIdx.x / 32 * ncols_dst : 0;
  const int row = blockIdx.x;
  const int blocks_per_row = ncols_x / QK8_0;
  const int row_offset = row * blocks_per_row;
  const int kqs = vdr * (lane % (qi / vdr));
  float sum[ncols_dst] = {};
  float gate_sum[ncols_dst] = {};
  const unsigned char *base=static_cast<const unsigned char*>(weights)+size_t(row_offset)*34;
#pragma unroll(steps)
  for (int kbx = lane / (qi / vdr); kbx < blocks_per_row;
       kbx += blocks_per_iter) {
    // A planar block's codes and scale, once for every input.
    int planar_v[vdr];
    half planar_d;
    const auto* codes=reinterpret_cast<const int*>(base)+8*kbx+kqs;
#pragma unroll
    for(int l=0;l<vdr;l++)planar_v[l]=codes[l];
    planar_d=reinterpret_cast<const half*>(base+32*blocks_per_row)[kbx];
#pragma unroll
    for (int j = 0; j < ncols_dst; ++j) {
      // The last wave may contain fewer than eight inputs. Its inactive
      // columns reuse a valid row; their results are never stored.
      const int token =
          ragged ? min(first_token + j, int(valid_tokens) - 1) : first_token + j;
      if constexpr (true) {
        static_assert(!has_gate);
        const block_q8_1* y = input + token * stride_col_y + kbx;
        int u[vdr];
#pragma unroll
        for (int i = 0; i < vdr; ++i)
          u[i] = get_int_b4(y->qs, kqs + i);
        // vec_dot_q8_0_q8_1 as it compiles: d0 * sumi, then one fma with
        // d1 into the sum, spelled out (uncontracted) so that unrolling
        // keeps it.
        int sumi = 0;
#pragma unroll
        for (int i = 0; i < vdr; ++i)
          sumi = ggml_hip_dp4a(planar_v[i], u[i], sumi);
        const float p =
            __fmul_rn(__half2float(planar_d), static_cast<float>(sumi));
        sum[j] = __builtin_fmaf(p, __low2float(y->ds), sum[j]);
      } else {
        sum[j] += vec_dot_q8_0_q8_1(
            weights, input + token * stride_col_y + kbx,
            row_offset + kbx, kqs);
      }
      if constexpr (has_gate) {
        gate_sum[j] += vec_dot_q8_0_q8_1(
            gate, input + token * stride_col_y + kbx, row_offset + kbx, kqs);
      }
    }
  }
  if constexpr (scatter) {
    static_assert(token_waves == 1 && !ragged);
    constexpr int shift = 5 - ScatterLevels(ncols_dst);
    // Both reductions run on the full wave; only the stores are per lane.
    float value = scatter_reduce_sum(sum, lane);
    float gate_value = 0.0f;
    if constexpr (has_gate)
      gate_value = scatter_reduce_sum(gate_sum, lane);
    const int token = lane >> shift;
    if ((lane & ((1 << shift) - 1)) == 0 && token < ncols_dst) {
      if constexpr (has_gate)
        value *= ggml_hip_op_silu_single(gate_value);
      output[token * nrows_x + row] = value;
    }
    return;
  }
#pragma unroll
  for (int j = 0; j < ncols_dst; ++j) {
    sum[j] = warp_reduce_sum<32>(sum[j]);
    if constexpr (has_gate)
      gate_sum[j] = warp_reduce_sum<32>(gate_sum[j]);
    if (lane == 0 && (token_waves == 1 || first_token + j < valid_tokens)) {
      float value = sum[j];
      if constexpr (has_gate)
        value *= ggml_hip_op_silu_single(gate_sum[j]);
      output[(first_token + j) * nrows_x + row] = value;
    }
  }
}
}

#include <vector>
#include <random>
#include <fstream>
#include <cmath>
#include <cstdio>
#include <stdexcept>
using namespace qwen4exp_mmq;
#define HIP(e) do{auto s=(e);if(s!=hipSuccess){fprintf(stderr,"%s:%d: %s\n",#e,__LINE__,hipGetErrorString(s));exit(2);}}while(0)
using Bytes=std::vector<unsigned char>;
template<class T> T* upload(const std::vector<T>& v){
 T *p=nullptr; HIP(hipMalloc(&p,v.size()*sizeof(T)));HIP(hipMemcpy(p,v.data(),v.size()*sizeof(T),hipMemcpyHostToDevice));return p;
}
std::vector<block_q8_1> makeinputs(int k){
 std::mt19937 rng(9234); std::vector<block_q8_1> in(4*k/32);
 for(auto &b: in){int sum=0; for(auto &c:b.qs){c=(rng()%255)-127;sum+=c;}
 float d=(8+rng()%90)*.0002f;b.ds=__floats2half2_rn(d,d*sum);}
 return in;
}
Bytes readmodel(const char *name,long long off,size_t n){
 Bytes x(n);std::ifstream f(name,std::ios::binary);f.seekg(off);if(!f.read((char*)x.data(),n))throw std::runtime_error("short read");return x;
}
template<class F> void compare(const char* name,int k,int rows,int tokens,size_t bytes,int count,int variants,F run){
 std::vector<float> zero(size_t(rows)*tokens*count),ref(zero),out(zero);
 float* d=upload(zero);
 hipEvent_t a,b;HIP(hipEventCreate(&a));HIP(hipEventCreate(&b));
 auto batch=[&](int v){for(int i=0;i<count;i++)run(v,i,d+size_t(i)*rows*tokens);};
 for(int v=0;v<variants;++v){
  HIP(hipMemset(d,0xfe,zero.size()*4));batch(v);HIP(hipGetLastError());HIP(hipMemcpy(out.data(),d,out.size()*4,hipMemcpyDeviceToHost));
  if(!v)ref=out;
  int bad=0;for(size_t i=0;i<out.size();i++)bad+=memcmp(&ref[i],&out[i],4)!=0 || !std::isfinite(out[i]) || out[i]==-1.69473953e38f;
  printf("CHECK %s %d %d %d %d %d %zu %.8g\n",name,k,rows,tokens,v,bad,out.size(),out[13]);fflush(stdout);if(bad)exit(3);
 }
 for(int i=0;i<variants;++i)batch(i);
 HIP(hipDeviceSynchronize());
 for(int round=0;round<6;round++)for(int j=0;j<variants;j++){
  int v=round%2?variants-1-j:j;
  HIP(hipEventRecord(a));for(int i=0;i<6;i++)batch(v);HIP(hipEventRecord(b));HIP(hipEventSynchronize(b));
  float ms;HIP(hipEventElapsedTime(&ms,a,b));double us=ms*1000./(6*count);
  printf("TIME %s %d %d %d %d %d %.4f %.3f\n",name,k,rows,tokens,v,round,us,bytes/us/1000.);fflush(stdout);
 }
 HIP(hipEventDestroy(a));HIP(hipEventDestroy(b));HIP(hipFree(d));
}

template<int T> void matrix(int k,int rows,const unsigned char* w,const unsigned char* p,const block_q8_1 *in,int count){
 size_t stride=size_t(rows)*k/32*34;
 compare("gdn",k,rows,T,stride,count,3,[&](int v,int i,float* d){
  if(v==0){
   if constexpr(T==1) mul_mat_vec_q8_ahead<4><<<rows,32>>>(w+stride*i,in,d,k);
   else mul_mat_vec_q8<T,false,1,false,true><<<rows,32>>>(w+stride*i,nullptr,in,d,k,rows,k/32);
  }else if(v==1) split8<T,false,1,false,true,false,1><<<rows,32>>>(p+stride*i,nullptr,in,d,k,rows,k/32);
  else split8<T,false,1,false,true,false,4><<<rows,32>>>(p+stride*i,nullptr,in,d,k,rows,k/32);
 });
}
void test(const char* path,int k,int rows,const std::vector<long long>& offsets){
 const size_t stride=size_t(rows)*k/32*34;
 Bytes orig,packed(stride*offsets.size());
 for(auto off:offsets){
 auto data=readmodel(path,off,stride);
 auto dst=packed.data()+orig.size();orig.insert(orig.end(),data.begin(),data.end());
 for(int r=0;r<rows;r++){
 const int blocks=k/32;
 for(int b=0;b<blocks;b++){
 const auto* src=data.data()+34*(r*blocks+b);
 auto* base=dst+34*blocks*r;
 memcpy(base+32*b,src+2,32);memcpy(base+32*blocks+2*b,src,2);
 }}}
 auto *w=upload(orig),*p=upload(packed);auto *in=upload(makeinputs(k));
 matrix<1>(k,rows,w,p,in,offsets.size());matrix<2>(k,rows,w,p,in,offsets.size());
 matrix<3>(k,rows,w,p,in,offsets.size());matrix<4>(k,rows,w,p,in,offsets.size());
 HIP(hipFree(w));HIP(hipFree(p));HIP(hipFree(in));
}
int main(){
test("/models/Qwen4-35B-A3B-Uncensored-LangFix-Agentic-GGUF/Qwen4-35B-A3B-Uncensored-LangFix-Agentic-Q4_K_XL.gguf",2048,12288,{718738048,1255695744,1834760320,2904344448,3441302144,3978259840});
test("/models/Qwen4-35B-A3B-Uncensored-LangFix-Agentic-GGUF/Qwen4-35B-A3B-Uncensored-LangFix-Agentic-Q4_K_XL.gguf",4096,2048,{1246782848,1825847424,2362805120,3432389248,3969346944,4506304640,5575888768,6112846464,6649804160,7719388288,8256345984,8793303680});
}

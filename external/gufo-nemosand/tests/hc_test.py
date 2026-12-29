"""Exercise the assembled HC refresh on CPU, including the original HcReadRegs.
Only the HIP launch, vector types and wave reduction are emulated.
"""
from pathlib import Path
import subprocess

root = Path(__file__).resolve().parents[1]
gpu = (root / "build/module/hip/nemochonk_kernels_common.hpp").read_text()
gpu += (root / "build/module/hip/nemochonk_kernels.hip").read_text()
base = (root / "build/base/hip/nemochonk_kernels_common.hpp").read_text()
base += (root / "build/base/hip/nemochonk_kernels.hip").read_text()


def function(source, name):
    start = source.index(" " + name + "(")
    start = source.rindex("\n", 0, start) + 1
    return source[start:source.index("\n}", start) + 2] + "\n"


# Any change of arithmetic in the shared read needs explicit review.
shared = function(base, "HcReadRegs")
assert shared == function(gpu, "HcReadRegs")
source = r"""
#include <array>
#include <cassert>
#include <cmath>
#include <cstring>
#include <cstdio>
#define __device__
#define __global__
#define __launch_bounds__(n)
#define __shared__
struct float4 { float x,y,z,w; };
struct Index { int x; } threadIdx, blockIdx;
constexpr int kEmbd=3072, kStreams=3, kPerThread=12;
std::array<float,256> partial[2];
int call;
float total[2];
float BlockSum(float v,float*) {
  const int i = call++;
  partial[i][threadIdx.x] = v;
  return total[i];
}
float sum(std::array<float,256> p) {
  for (int delta=16; delta; delta/=2)
    for(int i=0; i<256; ++i) if (!(i&delta)) p[i]+=p[i+delta];
  for(int delta=128;delta>=32;delta/=2)
    for(int i=0;i<delta;i+=32) p[i]+=p[i+delta];
  return p[0];
}
"""
source += function(gpu, "HcRow")
source += shared.replace("ext_vector_type(4)", "vector_size(8)")
source += function(gpu, "HcRefreshKernel")
source += r"""
int main() {
  constexpr int stride=kEmbd+64, rows=5;
  static float s[rows*3*kEmbd], x[rows*stride], y[rows*stride], w[kEmbd];
  const float r[]{1,0,0}, r2[]{0,0,1}, mask[]{0,0.5f,0};
  constexpr float eps=1.e-5f;
  auto row=s+2*3*kEmbd;
  // Counterexample from the audit. The scalar order gives 0x3f800005.
  row[0]=1;
  for(int i:{1,2,3,1024,1025,1026,1027,2048,2049,2050,2051}) row[i]=0x1p-12f;
  for(int i=0;i<kEmbd;i++){
    row[kEmbd+i]=1;
    row[2*kEmbd+i]=i%11-5;
    w[i]=0.0183261744678f;
  }
  for (bool f16 : {false,true}) for (bool moe : {false,true}) {
    memset(x,0x5a,sizeof x);
    memset(y,0x5a,sizeof y);
    for (int pass=0;pass<2;pass++) {
      for(int b=0;b<3;b++) for(int t=0;t<256;t++){
        threadIdx.x=t; blockIdx.x=b; call=0;
        HcRefreshKernel(s,1,mask,r,w,x,moe?r2:nullptr,w,y,eps,stride,f16);
        assert(call==(b==1?1+moe:0));
      }
      total[0]=sum(partial[0]);
      total[1]=sum(partial[1]);
      assert(total[0]==1.0f);
    }
    float exact=0;
    for(int i=0;i<kEmbd;i++) exact+=row[2*kEmbd+i]*row[2*kEmbd+i];
    for(int i=0;i<kEmbd;i++){
      float a=(row[i]*(1.f/sqrtf(1.f/kEmbd+eps)))*w[i];
      int k=2*stride+i;
      if(f16) assert(reinterpret_cast<_Float16*>(x)[k]==(_Float16)a);
      else assert(x[k]==a);
      if(moe) assert(y[k]==(row[2*kEmbd+i]*(1.f/sqrtf(exact/kEmbd+eps)))*w[i]);
    }
    for(auto dst:{x,y}){
      int bytes=(dst==x && f16)?2:4;
      for(int i=0;i<int(sizeof x);i++)
        if((dst==y && !moe)||i<2*stride*bytes||i>=(2*stride+kEmbd)*bytes)
          assert(reinterpret_cast<unsigned char*>(dst)[i]==0x5a);
    }
  }
  puts("PASS HC: 0x3f800000, 3072 columns, F16/F32, MoE on/off, masked rows and padding");
}
"""
target = root / "build/hc_test"
subprocess.run(["nice", "-n", "15", "g++", "-std=c++20", "-O0", "-ffp-contract=off",
                "-fno-strict-aliasing", "-x", "c++", "-", "-o", target],
               input=source, text=True, check=True)
subprocess.run(["nice", "-n", "15", target], check=True)

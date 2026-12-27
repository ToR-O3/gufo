#include "qwen4exp_mmq_prelude.h"
namespace qwen4exp_mmq {
#include "qwen4exp_mmq.h"
#include "mmvq.hpp"
#include "unary.hpp"
#include "vecdotq.hpp"
#include "q8_planar.hpp"

static __device__ __forceinline__ float split4(
    const void * __restrict__ vbq, const block_q8_1 * __restrict__ bq8_1, const int & kbx, const int & iqs) {

    int j0=kbx%4096;
    const auto* data=static_cast<const unsigned char*>(vbq)+(kbx/4096)*4096*148;


    int    v[2];
    int    u[2*QR4_K];
    float d8[QR4_K];

    // iqs is in 0,2..30. bq8_offset = iqs/4 -> bq8_offset = 0, 2, 4, 6
    const int bq8_offset = QR4_K * ((iqs/2) / (QI8_1/2));

    // iqs = 0....3 -> bq8_offset = 0, want q4_offset = 0, 4, 8, 12
    // iqs = 4....7 -> bq8_offset = 2, want q4_offset = 32, 36, 40, 44
    // iqs = 8...11 -> bq8_offset = 4, want q4_offset = 64, 68, 72, 76
    // iqs = 12..15 -> bq8_offset = 6, want q4_offset = 96, 100, 104, 108

    const int * q4 = (const int *)(data+128*j0 + 16 * bq8_offset + 4 * ((iqs/2)%4));
    v[0] = q4[0];
    v[1] = q4[4];

    const auto* meta=data+4096*128;
    const uint8_t * sc = meta+4*4096+j0*16+4*(bq8_offset/2);
    const uint8_t * m  = sc + 2;

    for (int i = 0; i < QR4_K; ++i) {
        const block_q8_1 * bq8i = bq8_1 + bq8_offset + i;
        d8[i] = __low2float(bq8i->ds);

        const int * q8 = (const int *)bq8i->qs + ((iqs/2)%4);
        u[2*i+0] = q8[0];
        u[2*i+1] = q8[4];
    }

    return vec_dot_q4_K_q8_1_impl_vmmq(v, u, sc, m, reinterpret_cast<const half2*>(meta)[j0], d8);
}
static __device__ __forceinline__ float split5(
    const void * __restrict__ vbq, const block_q8_1 * __restrict__ bq8_1, const int & kbx, const int & iqs) {

    int j0=kbx%4096;
    const auto* data=static_cast<const unsigned char*>(vbq)+(kbx/4096)*4096*180;


    int   vl[2];
    int   vh[2];
    int    u[2*QR5_K];
    float d8[QR5_K];

    const int bq8_offset = QR5_K * ((iqs/2) / (QI8_1/2));
    const int * ql = (const int *)(data+128*j0 + 16 * bq8_offset + 4 * ((iqs/2)%4));
    const int * qh = (const int *)(data+128*4096+32*j0 + 4 * ((iqs/2)%4));

    vl[0] = ql[0];
    vl[1] = ql[4];

    vh[0] = qh[0] >> bq8_offset;
    vh[1] = qh[4] >> bq8_offset;

    const auto* meta=data+4096*160;
    const uint8_t * sc = meta+4*4096+j0*16+4*(bq8_offset/2);
    const uint8_t * m  = sc + 2;

#pragma unroll
    for (int i = 0; i < QR5_K; ++i) {
        const block_q8_1 * bq8i = bq8_1 + bq8_offset + i;
        d8[i] = __low2float(bq8i->ds);

        const int * q8 = (const int *)bq8i->qs + ((iqs/2)%4);
        u[2*i+0] = q8[0];
        u[2*i+1] = q8[4];
    }

    return vec_dot_q5_K_q8_1_impl_vmmq(vl, vh, u, sc, m, reinterpret_cast<const half2*>(meta)[j0], d8);
}
static __device__ __forceinline__ float split6(
    const void * __restrict__ vbq, const block_q8_1 * __restrict__ bq8_1, const int & kbx, const int & iqs) {

    int j0=kbx%4096;
    const auto* data=static_cast<const unsigned char*>(vbq)+(kbx/4096)*4096*210;


    const int bq8_offset = 2 * QR6_K * (iqs / (QI6_K/2)) + (iqs % (QI6_K/2)) / (QI6_K/4);
    const int scale_offset = (QI6_K/4) * (iqs / (QI6_K/2)) + (iqs % (QI6_K/2)) / (QI6_K/8);
    const int vh_shift = 2 * ((iqs % (QI6_K/2)) / (QI6_K/4));

    const int vl = get_int_b4(data+128*j0, iqs);
    const int vh = get_int_b4(data+4096*128+64*j0, (QI6_K/4) * (iqs / (QI6_K/2)) + iqs % (QI6_K/4)) >> vh_shift;

    const int8_t * scales = reinterpret_cast<const int8_t*>(data+4096*192+16*j0) + scale_offset;

    int    u[QR6_K];
    float d8[QR6_K];

#pragma unroll
    for (int i = 0; i < QR6_K; ++i) {
        u[i]  = get_int_b4(bq8_1[bq8_offset + 2*i].qs, iqs % QI8_1);
        d8[i] = __low2float(bq8_1[bq8_offset + 2*i].ds);
    }

    return vec_dot_q6_K_q8_1_impl_mmvq(vl, vh, u, scales, reinterpret_cast<const half*>(data+4096*208)[j0], d8);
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

template<int Q,bool split> __global__ void probe_k(const unsigned char* w, const block_q8_1* x,float* y,int k,int rows){
 int row=blockIdx.x*4+threadIdx.x/32,lane=threadIdx.x%32;
 const int rowid=blockIdx.y*rows+row;
 const int vdr=Q==6?1:2;
 const block_q8_1* src=x+(blockIdx.y/8)*(k/32);
 float value=0;
 for(int kb=lane/(32/vdr);kb<k/256;kb+=vdr){
  int idx=rowid*(k/256)+kb,iqs=lane*vdr%32;
  if constexpr(Q==4)value+=split?split4(w,src+8*kb,idx,iqs):vec_dot_q4_K_q8_1(w,src+8*kb,idx,iqs);
  if constexpr(Q==5)value+=split?split5(w,src+8*kb,idx,iqs):vec_dot_q5_K_q8_1(w,src+8*kb,idx,iqs);
  if constexpr(Q==6)value+=split?split6(w,src+8*kb,idx,iqs):vec_dot_q6_K_q8_1(w,src+8*kb,idx,iqs);
 }
 value=warp_reduce_sum<32>(value);if(!lane)y[rowid]=value;
}
template<int Q> void test(const char* path,long long off,int k,int rows){
 constexpr int B=4096,sz=Q==4?144:Q==5?176:210,sz2=Q==6?210:sz+4;
 const int experts=192;
 Bytes data=readmodel(path,off,size_t(sz)*B*experts);
 Bytes pack(size_t(sz2)*B*experts);
 for(int e=0;e<experts;e++)for(int j=0;j<B;j++){
  auto base=pack.data()+size_t(e)*B*sz2;
  auto src=data.data()+(e*B+j)*sz;
  if constexpr(Q==6){
   memcpy(base+128*j,src,128);memcpy(base+B*128+j*64,src+128,64);
   memcpy(base+B*192+16*j,src+192,16);
   memcpy(base+B*208+2*j,src+208,2);
  }else{
   memcpy(base+128*j,src+sz-128,128);
   if constexpr(Q==5)memcpy(base+B*128+32*j,src+16,32);
   auto meta=base+B*(sz-16);
   memcpy(meta+j*4,src,4);
   for(int l=0;l<8;l++){
    const unsigned char* c=src+4;
    auto dst=meta+4*B+16*j+(l/2)*4+l%2;
    dst[0]=l<4?(c[l]&63):((c[l+4]&15)|((c[l-4]>>6)<<4));
    dst[2]=l<4?(c[l+4]&63):((c[l+4]>>4)|((c[l]>>6)<<4));
   }
  }
 }
 auto w=upload(data),p=upload(pack);auto in=upload(makeinputs(k));
 for(int t=1;t<=4;t++){
  int n=8*t;
  compare(Q==6?"q6":Q==5?"q5":"q4",k,rows*8,t,size_t(sz)*B*n,experts/n,2,[&](int v,int i,float* d){
   if(v)probe_k<Q,true><<<dim3(rows/4,n),128>>>(p+size_t(i)*sz2*n*B,in,d,k,rows);
   else probe_k<Q,false><<<dim3(rows/4,n),128>>>(w+size_t(i)*sz*n*B,in,d,k,rows);
  });
 }
 HIP(hipFree(w));HIP(hipFree(p));HIP(hipFree(in));
}
int main(){
test<4>("/models/Qwen4-35B-A3B-Uncensored-LangFix-Agentic-GGUF/Qwen4-35B-A3B-Uncensored-LangFix-Agentic-Q4_K_XL.gguf",931140224,2048,512);
test<5>("/models/Qwen4-35B-A3B-Uncensored-LangFix-Agentic-GGUF/Qwen4-35B-A3B-Uncensored-LangFix-Agentic-Q4_K_XL.gguf",14155108480,2048,512);
test<5>("/models/Qwen4-35B-A3B-Uncensored-LangFix-Agentic-GGUF/Qwen4-35B-A3B-Uncensored-LangFix-Agentic-Q4_K_XL.gguf",745476736,512,2048);
test<6>("/models/Qwen4-35B-A3B-Uncensored-LangFix-Agentic-GGUF/Qwen4-35B-A3B-Uncensored-LangFix-Agentic-Q4_K_XL.gguf",9361581696,512,2048);
}

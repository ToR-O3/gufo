
#include <hip/hip_runtime.h>
#include <cstdio>
#include <cmath>
#include <vector>
#include <random>
#define HIP(e) do{auto rc=(e);if(rc!=hipSuccess){fprintf(stderr,"%s:%d: %s\n",#e,__LINE__,hipGetErrorString(rc));exit(2);}}while(0)
constexpr unsigned H=32,D=128,K=16,N=30,S=H*D*D,U=K*D+H*(D+2);
__device__ __forceinline__ float GdnLastUpdate(float state, float decay,
                                               float error, float key,
                                               float beta) {
  float value;
  asm volatile(
      "v_mul_f32 %0, %1, %2\n\t"
      "v_mul_f32 %0, %0, %3\n\t"
      "v_fma_f32 %0, %4, %5, %0"
      : "=&v"(value)
      : "v"(error), "v"(key), "v"(beta), "v"(state), "v"(decay));
  return value;
}
__global__ void replay(float* __restrict__ state,const float* __restrict__ update,int n,bool flush,float* __restrict__ out){
 const unsigned idx=blockIdx.x*blockDim.x+threadIdx.x;
 const unsigned layer=idx/(S/32),h=idx/(D*4)%H,kh=h%K,j=idx/4%D,i0=(idx%4)*32;
 float row[32];
 float *a=state+idx*32;
#pragma unroll
 for(int i=0;i<32;i++)row[i]=a[i];
 for(int t=0;t<n;t++){
  const float* r=update+(layer*16+t)*U;
  const float decay=r[K*D+h],beta=r[K*D+H+h],error=r[K*D+2*H+h*D+j];
#pragma unroll
  for(int i=0;i<32;i++){
   const float key=r[kh*D+i0+i];
   const float correction=__fmul_rn(error,key);
   row[i]=i==31?GdnLastUpdate(row[i],decay,error,key,beta):__fmaf_rn(beta,correction,__fmul_rn(row[i],decay));
  }
 }
 if(flush){
#pragma unroll
  for(int i=0;i<32;i++)__builtin_nontemporal_store(row[i],a+i);
 }
 float s=0;
#pragma unroll
 for(int i=0;i<32;i++)s+=row[i];
 out[idx]=s;
}
int main(){
 std::mt19937 gen(779);
 std::vector<float> host(N*S),up(N*16*U);
 for(float& a:host)a=(int(gen()%2000)-1000)*.0001f;
 for(float& a:up)a=(int(gen()%2000)-1000)*.0001f;
 for(unsigned i=0;i<N*16;i++)for(unsigned h=0;h<H;h++)up[i*U+K*D+h]=.95f;
 float *state,*updates,*out;HIP(hipMalloc(&state,N*S*4));HIP(hipMalloc(&updates,N*16*U*4));HIP(hipMalloc(&out,N*S/32*4));
 HIP(hipMemcpy(updates,up.data(),up.size()*4,hipMemcpyHostToDevice));
 hipEvent_t a,b;HIP(hipEventCreate(&a));HIP(hipEventCreate(&b));
 for(int round=-1;round<6;round++)for(int ix=0;ix<9;ix++){
   int c=(round%2)?8-ix:ix;
   int rows[]={0,2,4,8,12,16,4,8,16};
   int n=rows[c];bool f=c>=6;
   HIP(hipMemcpy(state,host.data(),host.size()*4,hipMemcpyHostToDevice));
   HIP(hipEventRecord(a));for(int i=0;i<8;i++)replay<<<N*S/32/256,256>>>(state,updates,n,f,out);
   HIP(hipEventRecord(b));HIP(hipEventSynchronize(b));float ms;
   HIP(hipEventElapsedTime(&ms,a,b));float sum;HIP(hipMemcpy(&sum,out,sizeof(sum),hipMemcpyDeviceToHost));
   if(round>=0)printf("REPLAY %d %d %d %.4f %.8f\n",round,n,(int)f,ms*125.,sum);
 }
}

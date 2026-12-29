"""C++20 parser check only. No HIP library, linking, or device execution."""
from pathlib import Path
import subprocess

root = Path(__file__).resolve().parents[1]
gufo = root.parents[1]
inc = root / 'build' / 'cpu-syntax'
hip = inc / 'hip'
hip.mkdir(exist_ok=True, parents=True)
src = (gufo / 'tests/runtime/cache/fake_hip/hip/hip_runtime.h').read_text()
src = src.replace('hipErrorNotReady', '''hipErrorNotReady, hipErrorAssert,
  hipErrorContextIsDestroyed, hipErrorDeinitialized, hipErrorECCNotCorrectable,
  hipErrorIllegalAddress, hipErrorLaunchFailure, hipErrorLaunchTimeOut, hipErrorNoDevice,''')
src = src.replace('hipMemcpyDeviceToHost }','hipMemcpyDeviceToHost, hipMemcpyDeviceToDevice }')
src += """
#define __host__
#define __device__
using __half = _Float16;
struct uint2 { unsigned x,y; };
struct uint4 { unsigned x,y,z,w; };
struct float2 { float x,y; };
struct float4 { float x,y,z,w; };
inline constexpr unsigned hipHostMallocNonCoherent = 4;
using hipMemGenericAllocationHandle_t = void*;
struct hipMemAccessDesc {};
struct hipMemAllocationProp {};
struct hipDeviceProp_t {
  char gcnArchName[128], luid[8];
  unsigned luidDeviceNodeMask;
  int warpSize;
};
enum { hipMemAttachGlobal, hipMemAdviseSetCoarseGrain, hipDeviceAttributeIntegrated };
template<class T> hipError_t hipMalloc(T**, std::size_t);
template<class T> hipError_t hipHostMalloc(T**, std::size_t, unsigned);
hipError_t hipHostGetDevicePointer(void**, void*, unsigned);
hipError_t hipMemset(void*, int, std::size_t);
hipError_t hipStreamWaitEvent(hipStream_t, hipEvent_t, unsigned);
hipError_t hipFree(void*);
hipError_t hipGetLastError();
hipError_t hipDeviceSynchronize();
hipError_t hipMallocManaged(void**, std::size_t, int);
hipError_t hipMemAdvise(void*, std::size_t, int, int);
hipError_t hipGetDevice(int*);
hipError_t hipDeviceGetAttribute(int*, int, int);
hipError_t hipGetDeviceProperties(hipDeviceProp_t*, int);
hipError_t hipMemcpy(void*, const void*, std::size_t, hipMemcpyKind);
hipError_t hipMemcpy2DAsync(void*,std::size_t,const void*,std::size_t,std::size_t,
                            std::size_t,hipMemcpyKind,hipStream_t);
hipError_t hipMemsetAsync(void*,int,std::size_t,hipStream_t);
"""
(hip / 'hip_runtime.h').write_text('#pragma once\n' + src)
for name in ('hip_fp16.h', 'hip_runtime_api.h'):
    (hip / name).write_text('#include "hip_runtime.h"\n')
build = root / 'build' / 'module'
files = ['nemochonk_runner.cpp', 'nemochonk_speculative.cpp', 'nemochonk_engine.cpp',
         'nemosand/projection.cpp', 'nemosand/assets.cpp', 'nemosand/vocab.cpp']
icu = root/'build/icu/usr/include'
files.extend(['nemosand/vocab_gguf.cpp', 'tests/cache/nemochonk_cache_test.cpp',
              'tests/oracle/nemochonk_oracle.cpp', 'tests/oracle/nemochonk_batch_check.cpp',
              'tests/oracle/nemochonk_spec_check.cpp'])
subprocess.run(['flock', root/'build/cpu.lock', 'nice', '-n', '15', 'g++', '-std=c++20',
                '-DENGINE_ENABLE_HIP', '-I.', '-I'+str(icu), '-I'+str(inc), '-I'+str(gufo/'include'),
                '-I'+str(gufo), '-fsyntax-only', '-fmax-errors=4', *files], cwd=build, check=True)
print('C++ syntax only with test declarations:', *files)

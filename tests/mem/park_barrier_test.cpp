// Regression for gufo-org/gufo#1544: a shared payload must be readable
// before the cache hands it to a restore or an asynchronous disk copy.
#include <hip/hip_runtime.h>

#include <cassert>
#include <cstdio>
#include <string>

#include "src/core/hip/remap_barrier_device.hpp"
#include "src/core/hip/state_page_pool.hpp"
#include "src/core/hip/state_region.hpp"
#include "src/core/hip/state_shared_page.hpp"
#include "src/mem/remap_barrier.hpp"
int main() {
  using namespace gufo::mem;
  assert(hipSetDevice(0) == hipSuccess);
  InstallRemapBarrierDevice();
  const auto park = PagePark::ForDevice(0);
  if (!park) {
    std::puts("page sharing unavailable");
    return 77;
  }
  std::string error;
  auto region = Region::Create({.row_bytes = kPageBytes, .rows = 1}, &error);
  assert(region && region->Ensure(1, &error) && region->SettleRemaps(&error));
  const auto page = region->Share(0, kPageBytes);
  assert(page);
  RemapBarrier::NoteRemap();
  const auto settles = RemapBarrier::Stats().settles;
  const auto parked = park->Park(page);
  assert(parked);
  assert(!RemapBarrier::Pending());
  assert(RemapBarrier::Stats().settles == settles + 1);
  RemapBarrier::SetTranslationFlush(+[]() noexcept { return false; });
  RemapBarrier::NoteRemap();
  assert(!park->Park(page));
  assert(RemapBarrier::Pending());
  InstallRemapBarrierDevice();
  assert(park->Park(page) && !RemapBarrier::Pending());
  std::puts("mem_park_barrier_test: ok");
}

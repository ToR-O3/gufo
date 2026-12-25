#include <atomic>
#include <gufo/ext/families/qwen/models/qwen4_35b_a3b/routed_iq4.hpp>
#include <stdexcept>

namespace gufo::ext::qwen::qwen4 {
namespace {
std::atomic<RoutedIq4> kernel{nullptr};
std::atomic<RoutedIq4GatedF32> gated_f32{nullptr};
std::atomic<RoutedIq4Prefill> prefill{nullptr};
std::atomic<RoutedIq4GatedF16> gated_f16{nullptr};
std::atomic<bool> bounded_tiles{false};
}  // namespace

void RegisterRoutedIq4(RoutedIq4 fn) {
  RoutedIq4 previous = nullptr;
  if (!fn || (!kernel.compare_exchange_strong(previous, fn) && previous != fn))
    throw std::logic_error("conflicting Qwen4 routed IQ4_XS kernel");
}

RoutedIq4 GetRoutedIq4() noexcept {
  return kernel.load();
}
void RegisterRoutedIq4Prefill(RoutedIq4Prefill fn) {
  RoutedIq4Prefill previous = nullptr;
  if (!fn || (!prefill.compare_exchange_strong(previous, fn) && previous != fn))
    throw std::logic_error("conflicting Qwen4 routed IQ4_XS prefill kernel");
}

RoutedIq4Prefill GetRoutedIq4Prefill() noexcept {
  return prefill.load();
}
void RegisterRoutedIq4GatedF32(RoutedIq4GatedF32 fn) {
  RoutedIq4GatedF32 previous = nullptr;
  if (!fn ||
      (!gated_f32.compare_exchange_strong(previous, fn) && previous != fn))
    throw std::logic_error("conflicting Qwen4 fused FP32 IQ4_XS kernel");
}

RoutedIq4GatedF32 GetRoutedIq4GatedF32() noexcept {
  return gated_f32.load();
}
void RegisterRoutedIq4GatedF16(RoutedIq4GatedF16 fn) {
  RoutedIq4GatedF16 previous = nullptr;
  if (!fn ||
      (!gated_f16.compare_exchange_strong(previous, fn) && previous != fn))
    throw std::logic_error("conflicting Qwen4 fused IQ4_XS kernel");
}

RoutedIq4GatedF16 GetRoutedIq4GatedF16() noexcept {
  return gated_f16.load();
}
void RegisterRoutedIq4BoundedGatedF16(RoutedIq4GatedF16 fn) {
  RegisterRoutedIq4GatedF16(fn);
  bounded_tiles.store(true);
}
bool HasRoutedIq4BoundedGatedF16() noexcept {
  return bounded_tiles.load();
}
}  // namespace gufo::ext::qwen::qwen4

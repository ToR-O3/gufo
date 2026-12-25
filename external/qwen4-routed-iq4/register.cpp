#include <gufo/ext/families/qwen/models/qwen4_35b_a3b/routed_iq4.hpp>

#include "kernel.hpp"

void qwen4_routed_iq4_initialize() {
  gufo::ext::qwen::qwen4::RegisterRoutedIq4(&Qwen4RoutedIq4);
  gufo::ext::qwen::qwen4::RegisterRoutedIq4GatedF32(&Qwen4RoutedIq4GatedF32);
  gufo::ext::qwen::qwen4::RegisterRoutedIq4BoundedGatedF16(
      &Qwen4RoutedIq4GatedF16);
  gufo::ext::qwen::qwen4::RegisterRoutedIq4Prefill(&Qwen4RoutedIq4Prefill);
}

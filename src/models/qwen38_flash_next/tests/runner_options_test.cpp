#include <cassert>
#include <cstddef>
#include <limits>
#include <string>

#include "src/families/qwen/qwen4exp_engine/runner.hpp"

#if defined(ENGINE_ENABLE_HIP)
#include "src/families/qwen/qwen4exp_engine/stages.hpp"
#include "src/families/qwen/qwen4exp_engine/weight_source.hpp"
#include "src/models/qwen38_flash_next/tests/flash_next_options.hpp"
#endif

namespace qfn = gufo::models::qwen4exp;

static_assert(qfn::DecodeConcurrencyForSessions(0) == 1);
static_assert(qfn::DecodeConcurrencyForSessions(1) == 1);
static_assert(qfn::DecodeConcurrencyForSessions(2) == 2);
static_assert(qfn::DecodeConcurrencyForSessions(4) == 4);
static_assert(qfn::DecodeConcurrencyForSessions(8) == 8);
static_assert(qfn::DecodeConcurrencyForSessions(9) == 8);
static_assert(qfn::DecodeConcurrencyForSessions(
                  std::numeric_limits<std::size_t>::max()) == 8);

int main() {
#ifdef ENGINE_ENABLE_HIP
  // Only the built-in GGUF source accepts an extra PLE file.
  qfn::ModelOptions options;
  options.ple_model_path = "unused-ple.gguf";
  std::string error;
  auto model = qfn::Model::Load(
      "unused-model.gguf", qwen38_flash_next_test::FlashNext(options), nullptr,
      gufo::ext::qwen::qwen4exp::CreateGgufWeightSource("Qwen3.8-Flash-Next"),
      &error);
  assert(!model);
  assert(error == "external PLE requires a GGUF weight source");
#endif
}

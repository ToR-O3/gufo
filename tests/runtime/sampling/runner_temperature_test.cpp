#include <array>
#include <memory>

#include "src/runtime/sampling/sampling.hpp"
#include "tests/support/doctest.hpp"

namespace {
using gufo::sampling::ReasoningBudget;
using gufo::sampling::SamplerState;
using gufo::sampling::SamplingConfig;

TEST_CASE("runner temperature follows committed thought headers") {
  const std::array<float, 4> logits{2.0F, 1.1F, 0.1F, 1.9F};
  SamplingConfig config{.temperature = 0.6F,
                        .seed = 24,
                        .repeat_penalty = 1.1F,
                        .thinking_temperature = 0.93F};
  SamplerState sampler(config);
  for (bool thinking : {false, true, true, false, true, false}) {
    const auto before = sampler.rng_state();
    auto fixed = config;
    fixed.temperature = thinking ? 0.93F : 0.6F;
    fixed.thinking_temperature.reset();
    SamplerState reference(fixed, sampler.history());
    reference.SetRngState(before);
    sampler.SetRunnerThinking(thinking);
    CHECK(sampler.config().temperature == fixed.temperature);
    CHECK(sampler.rng_state() == before);
    const auto actual = sampler.Distribution(logits);
    const auto expected = reference.Distribution(logits);
    for (int i = 0; i < 4; ++i)
      CHECK(actual.probability(i) == expected.probability(i));
    const auto token = sampler.Sample(logits);
    CHECK(token == reference.Sample(logits));
    CHECK(sampler.rng_state() == reference.rng_state());
    sampler.Accept(token);
    CHECK(sampler.config().temperature == 0.6F);
  }
}

TEST_CASE("runner temperature respects fixed requests and host budgets") {
  SamplerState fixed(SamplingConfig{.temperature = 0.3F});
  fixed.SetRunnerThinking(true);
  CHECK(fixed.config().temperature == 0.3F);
  auto budget = std::make_shared<ReasoningBudget>();
  budget->tokens = ReasoningBudget::kUnlimited;
  budget->ends = {2};
  budget->forced = {2};
  SamplerState host(SamplingConfig{.temperature = 0.0F,
                                   .reasoning_budget = budget,
                                   .thinking_temperature = 0.93F});
  host.SetRunnerThinking(false);
  CHECK(host.config().temperature == 0.93F);
  host.Accept(2);
  host.SetRunnerThinking(true);
  CHECK(host.config().temperature == 0.0F);
}
}  // namespace

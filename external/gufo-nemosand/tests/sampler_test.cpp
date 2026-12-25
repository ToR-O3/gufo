#include <array>
#include <cassert>
#include <cmath>
#include <iostream>

#include "nemosand/settings.hpp"
#include "nemosand/temperature_sampler.hpp"

using namespace gufo::models::nemochonk::sand;
using namespace gufo::sampling;

int main() {
  const auto cfg = nemosand::ParseSettings(gufo::json::parse(R"json({
    "version":1, "mode":"shuffled", "engram":"/e", "vocab":"/v", "adapter_dir":"/a",
    "alpha":0.8, "tau":0.05, "shuffle_seed":18446744073709551614,
    "phase":{"enabled":true,"thinking":{"alpha":0,"tau":0.125},
             "answer":{"alpha":0.9,"tau":0.15}}})json"));
  assert(cfg.shuffle_seed == UINT64_MAX - 1);
  assert(cfg.thinking.alpha == 0 && cfg.answer.tau == 0.15f);
  SamplingConfig c;
  c.seed = 510;
  c.temperature = 0.6f;
  c.thinking_temperature = 0.93f;
  c.frequency_penalty = 0.1f;
  c.presence_penalty = 0.3f;
  auto budget = std::make_shared<ReasoningBudget>();
  budget->opener = 34;
  budget->tokens = ReasoningBudget::kUnlimited;
  budget->forced = {35};
  budget->ends = {35};
  c.reasoning_budget = budget;
  // Reproduce the host preview with equal rows. The pending token must
  // carry both the RNG and the deferred draw from the sampler copy.
  for (auto thought : {std::optional<float>{}, std::optional<float>{0.6f},
                       std::optional<float>{0.93f}}) {
    auto config = c;
    config.thinking_temperature = thought;
    config.frequency_penalty = config.presence_penalty = 0;
    std::array<float, 64> logits{};
    SamplerState ref(config), actual(config);
    auto copy = actual;
    TemperatureSampler phase(copy, {9, 0.6f, 0.93f, 20, false});
    const bool use_phase = thought && *thought != config.temperature;
    const auto id =
        use_phase ? phase.Sample(logits, copy) : copy.Sample(logits);
    const auto preview = copy.SaveDrawState();
    assert(id == ref.Sample(logits));
    actual.RestoreDrawState(preview);
    actual.Accept(id);
    ref.Accept(id);
    if (use_phase)
      phase.Accept(id, "x");
    const auto next =
        use_phase ? phase.Sample(logits, actual) : actual.Sample(logits);
    assert(next == ref.Sample(logits));
    assert(actual.rng_state() == ref.rng_state());
    assert(actual.SaveDrawState().pending == ref.SaveDrawState().pending);
    std::cout << "preview " << (thought ? std::to_string(*thought) : "omitted")
              << " IDs " << id << "," << next << " PASS\n";
  }
  SamplerState request(c);
  TemperatureSampler phases(request, {9, 0.6f, 0.93f, 20, false});
  std::array<float, 64> scores{};
  scores[45] = 1;
  scores[46] = 2;
  std::array<TokenId, 8> ids{34, 45, 35, 46, 34, 46, 35, 45};
  for (std::size_t i = 0; i < ids.size(); ++i) {
    // Independent fixed temperature sampler from the first draw, preserving
    // penalties and reusing exactly the same RNG state at the current row.
    auto fixed = c;
    fixed.reasoning_budget.reset();
    fixed.thinking_temperature.reset();
    fixed.temperature = i % 4 == 1 || i % 4 == 2 ? 0.93f : 0.6f;
    SamplerState control(fixed);
    control.Accept(std::span(ids).first(i));
    control.CopyDrawStateFrom(request);
    auto& active = phases.Active(request);
    assert(active.config().temperature == fixed.temperature);
    const auto ref = control.Distribution(scores);
    const auto actual = active.Distribution(scores);
    for (TokenId j = 0; j < scores.size(); ++j)
      assert(actual.probability(j) == ref.probability(j));
    assert(phases.Sample(scores, request) == control.Sample(scores));
    assert(request.rng_state() == control.rng_state());
    phases.Accept(ids[i], "x");
    request.Accept(ids[i]);
  }
  std::array<TokenId, 1> close{35};
  std::array<float, 1> mass{1};
  auto draft = phases.path();
  assert(draft.Propose(34, "") && draft.position.temperature() == 0.93f);
  assert(draft.Propose(35, "") && draft.position.temperature() == 0.6f);
  assert(!phases.position().thinking);
  auto tentative = phases;
  tentative.Accept(34, "");
  auto working = TemperatureSampler::Carrier(request);
  scores[35] = -1000;
  auto correction = tentative.Verify(scores, 35, close, mass, 1, working);
  assert(!correction.accepted && correction.token != 35);
  assert(tentative.position().thinking && !phases.position().thinking);
  scores[35] = 1000;
  auto accepted = tentative.Verify(scores, 35, close, mass, 1, working);
  assert(accepted.accepted && accepted.token == 35);
  tentative.Accept(accepted.token, "");
  assert(tentative.Active(working).config().temperature == 0.6f);
  // The closing delimiter spans two *ordinary* tokens. Exercise the
  // actual grammar, including rejection, without a tokenizer or a model.
  auto binding = std::make_shared<TokenConstraint>();
  binding->grammar = JsonConstraint::WithReasoning(JsonConstraint::Object(),
                                                   "[/THINK]", "[THINK]");
  binding->vocabulary =
      std::make_shared<ConstraintVocabulary>(64, [](TokenId id) {
        using Piece = ConstraintVocabulary::Piece;
        switch (id) {
          case 34:
            return Piece{"[THINK]"};
          case 35:
            return Piece{"[/THINK]"};
          case 40:
            return Piece{"[/TH"};
          case 41:
            return Piece{"INK]"};
          case 42:
            return Piece{"{}"};
          default:
            return Piece{"x"};
        }
      });
  c.constraint = binding;
  SamplerState constrained(c);
  TemperatureSampler target(constrained, {9, 0.6f, 0.93f, 20, true});
  target.Accept(34, "[THINK]");
  auto branch = target.path();
  assert(branch.Propose(40, "[/TH") && branch.position.thinking);
  assert(branch.Propose(41, "INK]") && branch.position.temperature() == 0.6f);
  assert(!branch.Propose(45, "x"));
  assert(branch.Propose(42, "{}"));
  assert(target.position().thinking);
  target.Accept(40, "[/TH");
  assert(target.position().thinking);
  target.Accept(41, "INK]");
  assert(target.position().temperature() == 0.6f);
  target.Accept(42, "{}");
  std::cout << "PASS split grammar close / speculative isolation\n";
  std::cout << "PASS v0.44 JSON uint64 / sampler 8 rows x 64 logits / RNG / "
               "penalty / residual\n";
}

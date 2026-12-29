#pragma once

#include <gufo/ext/sampling.hpp>
#include <optional>
#include <stdexcept>
#include <utility>

#include "nemosand/temperature.hpp"

namespace gufo::models::nemochonk::sand {

// Both fixed-temperature samplers have the same penalty and grammar history.
// Only the active one draws. The caller's sampler carries the authoritative
// random stream, including across speculative rejection and preview.
class TemperatureSampler {
public:
  using Sampler = sampling::SamplerState;
  using Token = sampling::TokenId;

  // The draft and verifier each take a snapshot. The grammar can leave
  // reasoning on an ordinary text token even without a control ID.
  struct Path {
    TemperatureCursor position;
    std::optional<Sampler> grammar;

    void Accept(Token id, std::string_view bytes) {
      const bool was_thinking = position.thinking;
      position.Accept(id, bytes);
      if (grammar) {
        const bool observed = grammar->config().temperature == position.thought;
        grammar->Accept(id);
        if (was_thinking && observed &&
            grammar->config().temperature != position.thought)
          position.Close();
      }
    }

    bool Propose(Token id, std::string_view bytes) {
      // Keep the sampled proposal and q intact. The target rejects an
      // inadmissible token, so do not condition another proposal on it.
      if (grammar && !grammar->AllowsToken(id))
        return false;
      Accept(id, bytes);
      return true;
    }
  };

  TemperatureSampler(const Sampler& initial, TemperatureCursor position)
      : path_{position, std::nullopt},
        answer_(Fixed(initial, position.answer)),
        thought_(Fixed(initial, position.thought)) {
    // The host recognizes an implicit grammar close (textual close or tool
    // header) in the first thought. Control IDs handle repeated openings.
    if (initial.HasConstraint())
      path_.grammar = initial;
  }

  const TemperatureCursor& position() const { return path_.position; }
  const Path& path() const { return path_; }

  Sampler& Active(const Sampler& draws) {
    auto& sampler = path_.position.thinking ? thought_ : answer_;
    sampler.CopyDrawStateFrom(draws);
    return sampler;
  }

  void Accept(Token id, std::string_view bytes) {
    answer_.Accept(id);
    thought_.Accept(id);
    path_.Accept(id, bytes);
  }

  Token Sample(std::span<const float> row, Sampler& draws) {
    if (path_.position.force_close())
      return TemperatureCursor::kClose;
    auto& sampler = Active(draws);
    const auto id = sampler.Sample(row);
    draws.CopyDrawStateFrom(sampler);
    return id;
  }

  VerificationDecision Verify(std::span<const float> row, Token draft,
                              std::span<const Token> ids,
                              std::span<const float> probs, double q,
                              Sampler& draws) {
    if (path_.position.force_close())
      return {TemperatureCursor::kClose, draft == TemperatureCursor::kClose};
    auto& sampler = Active(draws);
    if (!sampler.config().uses_random_sampling()) {
      const auto id = sampler.Sample(row);
      draws.CopyDrawStateFrom(sampler);
      return {id, id == draft};
    }
    const auto target = sampler.Distribution(row);
    return VerifyDraw(
        draft, target.probability(draft), q, draws.Uniform(), [&] {
          return target.SampleResidual(ids, probs, draws.mutable_rng_state());
        });
  }

  // Route every position through the verifier's sampled callbacks even if
  // one phase is greedy. This carrier never selects a token itself.
  static Sampler Carrier(const Sampler& source) {
    sampling::SamplingConfig c;
    c.logprobs = source.config().logprobs;
    c.temperature = 1.0F;
    c.seed = 0;
    Sampler carrier(c);
    carrier.CopyDrawStateFrom(source);
    return carrier;
  }

private:
  static Sampler Fixed(const Sampler& source, float temperature) {
    auto c = source.config();
    c.temperature = temperature;
    c.thinking_temperature.reset();
    c.reasoning_budget.reset();
    c.seed = 0;  // Active() takes the request RNG, never reseed it.
    return Sampler(c, source.history());
  }

  Path path_;
  Sampler answer_, thought_;
};

}  // namespace gufo::models::nemochonk::sand

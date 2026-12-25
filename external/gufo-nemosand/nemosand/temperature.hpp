#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string_view>

namespace gufo::models::nemochonk::sand {

// Cursor immediately before the next draw. Cheap copies for tentative MTP
// paths. The budget belongs to the request, not to an individual thought.
struct TemperatureCursor {
  using Id = std::uint32_t;
  static constexpr std::size_t kUnlimited =
      std::numeric_limits<std::size_t>::max();
  static constexpr Id kOpen = 34;
  static constexpr Id kClose = 35;
  Id tool;
  float answer;
  float thought;
  std::size_t remaining;
  bool strict_json;
  bool thinking{false};
  bool sealed{false};
  int continuation{0};

  [[nodiscard]] float temperature() const noexcept {
    return thinking ? thought : answer;
  }

  [[nodiscard]] bool force_close() const noexcept {
    return thinking && remaining == 0 && continuation == 0;
  }

  // History can contain previous turns, or an unfinished assistant turn
  // restored from a snapshot. Start after the latest template boundary.
  template<typename TokenBytes>
  void Restore(std::span<const std::int32_t> ids, Id inst, Id result, Id eos,
               TokenBytes bytes) {
    std::size_t from = ids.size();
    while (from > 0) {
      const auto id = static_cast<Id>(ids[from - 1]);
      if (id == inst || id == result || id == eos)
        break;
      --from;
    }
    for (const auto value : ids.subspan(from)) {
      const auto id = static_cast<Id>(value);
      Accept(id, bytes(id));
    }
  }

  void Close() noexcept {
    thinking = false;
    continuation = 0;
    sealed = sealed || strict_json;
  }

  void Accept(Id token, std::string_view bytes) noexcept {
    if (token == tool) {
      Close();
      sealed = true;  // No thoughts inside a tool name or its arguments.
    } else if (token == kClose) {
      Close();
    } else if (!thinking) {
      if (token == kOpen && !sealed)
        thinking = true;
      else if (strict_json &&
               bytes.find_first_not_of(" \t\n\r") != std::string_view::npos)
        sealed = true;
    } else if (remaining != kUnlimited) {
      if (remaining != 0)
        --remaining;
      // A single code point can span more than two byte-level tokens.
      for (const unsigned char c : bytes) {
        if (continuation && (c & 0xC0U) == 0x80U)
          --continuation;
        else
          continuation = c >= 0xF0 && c < 0xF5   ? 3
                         : c >= 0xE0 && c < 0xF0 ? 2
                         : c >= 0xC2 && c < 0xE0 ? 1
                                                 : 0;
      }
    }
  }
};

struct VerificationDecision {
  TemperatureCursor::Id token;
  bool accepted;
};

// The verifier has already checked that q is positive and normalized.
// Consume the residual draw only if the proposal was rejected.
template<typename SampleResidual>
VerificationDecision VerifyDraw(TemperatureCursor::Id draft, double p, double q,
                                double uniform, SampleResidual residual) {
  if (uniform * q < p)
    return {draft, true};
  return {residual(), false};
}

}  // namespace gufo::models::nemochonk::sand

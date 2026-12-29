#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace nemosand {

// Byte-level BPE over a short, already delimited window. Never recognizes
// literal special-token spellings and never appends BOS or EOS.
class Vocab {
public:
  using Ids = std::array<std::uint64_t, 4>;
  Vocab(const std::string& gguf_path, const std::string& map_path);
  Vocab(std::span<const std::string_view> tokens,
        std::span<const std::string_view> merges,
        std::vector<std::int64_t> token_map);
  [[nodiscard]] std::optional<Ids> Tail(std::string_view bytes) const;

private:
  struct Merge {
    std::uint32_t rank, result;
  };
  std::array<std::uint32_t, 256> bytes_{};
  std::unordered_map<std::uint64_t, Merge> merges_;
  std::vector<std::int64_t> map_;
};

namespace detail {
bool PunctOrSymbol(char32_t codepoint);
}
}  // namespace nemosand

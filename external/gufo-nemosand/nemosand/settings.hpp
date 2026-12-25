#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <gufo/ext/json.hpp>
#include <limits>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>

namespace nemosand {

enum class Region : std::uint8_t { Input, Thinking, Answer };

inline Region NextRegion(Region current, std::int32_t id) {
  switch (id) {
    case 1:
    case 2:
    case 3:
    case 7:
    case 17:
    case 18:
      return Region::Input;
    case 4:
    case 8:
    case 35:
      return Region::Answer;
    case 34:
      return Region::Thinking;
    default:
      return current;
  }
}

struct Strength {
  float alpha{}, tau{};
};

struct Settings {
  std::string engram, vocab, adapter_dir;
  bool prefill_only{};
  std::optional<std::uint64_t> shuffle_seed;
  bool phase{};
  Strength common, thinking, answer;

  Strength At(Region region, bool prompt) const {
    if (prefill_only && !prompt)
      return {};
    if (!phase || region == Region::Input)
      return common;
    return region == Region::Thinking ? thinking : answer;
  }

  // No path aliases, inactive parameters or sampling settings in KV identity.
  std::string Key() const {
    const auto pair = [](Strength s) {
      return std::to_string(std::bit_cast<std::uint32_t>(s.alpha)) + "," +
             std::to_string(std::bit_cast<std::uint32_t>(s.tau));
    };
    std::string key =
        "nemosand:v2:8daeed473b134b5d449faa974084494052331878:slot0:w8:stream2:"
        "q8:control1:";
    key += prefill_only ? "prefill" : "all";
    if (shuffle_seed)
      key += ":shuffle:" + std::to_string(*shuffle_seed);
    key += ":" + pair(common);
    if (phase)
      key += ":phase:" + pair(thinking) + ":" + pair(answer);
    return key;
  }
};

using Json = gufo::json::Value;

inline const Json& Field(const Json& obj, const char* key) {
  if (const auto* value = obj.find(key))
    return *value;
  throw std::invalid_argument(std::string("NemoSand: missing ") + key);
}

inline void CheckKeys(const Json& obj,
                      std::initializer_list<std::string_view> keys) {
  if (!obj.is_object())
    throw std::invalid_argument("NemoSand: expected an object");
  std::set<std::string_view> seen;
  for (const auto& item : obj.members()) {
    const auto& key = item.first;
    if (std::find(keys.begin(), keys.end(), key) == keys.end() ||
        !seen.insert(key).second)
      throw std::invalid_argument("NemoSand: unknown or duplicate key " + key);
  }
}

inline std::uint64_t Unsigned(const Json& value, const std::string& key) {
  // Preserve every digit of a seed or metadata integer, even above 2^53.
  const auto digits = value.dump(Json::Numbers::kAsParsed);
  std::uint64_t result{};
  const auto* end = digits.data() + digits.size();
  const auto [p, ec] = std::from_chars(digits.data(), end, result);
  if (!value.is_number() || ec != std::errc{} || p != end)
    throw std::invalid_argument("NemoSand: expected unsigned integer for " +
                                key);
  return result;
}

inline Settings ParseSettings(const Json& root) {
  CheckKeys(root, {"version", "mode", "engram", "vocab", "adapter_dir", "alpha",
                   "tau", "phase", "shuffle_seed"});
  if (Unsigned(Field(root, "version"), "version") != 1)
    throw std::invalid_argument("NemoSand: expected version 1");
  Settings s;
  const auto& mode = Field(root, "mode").str();
  if (mode != "all" && mode != "prefill" && mode != "shuffled")
    throw std::invalid_argument("NemoSand: invalid mode " + mode);
  s.prefill_only = mode == "prefill";
  if (mode == "shuffled")
    s.shuffle_seed = Unsigned(Field(root, "shuffle_seed"), "shuffle_seed");
  else if (root.find("shuffle_seed"))
    throw std::invalid_argument(
        "NemoSand: shuffle_seed requires shuffled mode");
  const auto path = [&](const char* name) {
    const auto& p = Field(root, name).str();
    if (p.empty() || p.front() != '/' || p.find('\0') != std::string::npos)
      throw std::invalid_argument(std::string("NemoSand: invalid path for ") +
                                  name);
    return p;
  };
  s.engram = path("engram");
  s.vocab = path("vocab");
  s.adapter_dir = path("adapter_dir");
  const auto strength = [](const Json& obj) {
    const auto read = [&](const std::string& name) {
      const auto x = Field(obj, name.c_str()).as_double(-1);
      if (!std::isfinite(x) || x < 0 || x > std::numeric_limits<float>::max())
        throw std::invalid_argument("NemoSand: invalid " + name);
      return static_cast<float>(x);
    };
    return Strength{read("alpha"), read("tau")};
  };
  s.common = strength(root);
  if (const auto* phase = root.find("phase")) {
    CheckKeys(*phase, {"enabled", "thinking", "answer"});
    const auto& enabled = Field(*phase, "enabled");
    if (!enabled.is_bool())
      throw std::invalid_argument("NemoSand: phase.enabled must be boolean");
    s.phase = enabled.as_bool();
    for (const auto* name : {"thinking", "answer"}) {
      if (!s.phase && !phase->find(name))
        continue;
      const auto& group = Field(*phase, name);
      CheckKeys(group, {"alpha", "tau"});
      (name == std::string_view("thinking") ? s.thinking : s.answer) =
          strength(group);
    }
  }
  return s;
}

}  // namespace nemosand

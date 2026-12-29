#include <unicode/uchar.h>

#include <algorithm>
#include <bit>
#include <fstream>
#include <gufo/ext/gguf_reader.hpp>
#include <stdexcept>
#include <utility>

#include "nemosand/vocab.hpp"

namespace nemosand {

bool detail::PunctOrSymbol(char32_t cp) {
  return (U_GET_GC_MASK(static_cast<UChar32>(cp)) &
          (U_GC_P_MASK | U_GC_S_MASK)) != 0;
}

namespace {
template<typename T>
std::vector<T> Read(const std::string& path, std::size_t count) {
  const auto n = static_cast<std::streamoff>(count * sizeof(T));
  std::ifstream file(path, std::ios::binary | std::ios::ate);
  if (!file || file.tellg() != n)
    throw std::runtime_error("NemoSand: expected " + std::to_string(n) +
                             " bytes at " + path);
  std::vector<T> data(count);
  if (!file.seekg(0).read(reinterpret_cast<char*>(data.data()), n))
    throw std::runtime_error("NemoSand: short read at " + path);
  return data;
}

Vocab LoadVocab(const std::string& path, const std::string& map_path) {
  static_assert(std::endian::native == std::endian::little);
  constexpr std::size_t kTokens = 129280;
  const auto bytes = Read<char>(path, 5782365);
  std::string error;
  // The pinned tensorless first shard is self-contained for metadata.
  // OpenFile would also resolve the five unneeded weight shards.
  const auto reader =
      gufo::core::GgufReader::OpenMemory(bytes.data(), bytes.size(), &error);
  if (!reader)
    throw std::runtime_error("NemoSand: " + path + ": " + error);
  const auto tokens = reader->GetMetadataStringArray("tokenizer.ggml.tokens");
  const auto merges = reader->GetMetadataStringArray("tokenizer.ggml.merges");
  const auto* meta = reader->FindMetadata("deepseek41.engram.token_map");
  const auto* map =
      meta ? std::get_if<std::vector<std::int64_t>>(&meta->value) : nullptr;
  if (reader->GetTensorCount() != 0 ||
      reader->GetMetadataString("tokenizer.ggml.pre") != "joyai-llm" ||
      tokens.size() != kTokens || merges.size() != 127741 || !map ||
      map->size() != kTokens)
    throw std::runtime_error("NemoSand: unexpected DeepSeek vocabulary in " +
                             path);
  auto adapter = Read<std::int64_t>(map_path, kTokens);
  if (*map != adapter)
    throw std::runtime_error("NemoSand: token map differs from " + map_path);
  const auto [lo, hi] = std::minmax_element(adapter.begin(), adapter.end());
  if (*lo < 0 || *hi != 99091)
    throw std::runtime_error("NemoSand: invalid compressed token range in " +
                             path);
  // The constructor consumes the borrowed spellings before bytes goes away.
  return Vocab(tokens, merges, std::move(adapter));
}
}  // namespace

Vocab::Vocab(const std::string& gguf_path, const std::string& map_path)
    : Vocab(LoadVocab(gguf_path, map_path)) {}
}  // namespace nemosand

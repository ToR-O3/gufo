#include "nemosand/assets.hpp"

#include <sys/mman.h>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <gufo/ext/gguf_reader.hpp>
#include <gufo/ext/sha256.hpp>

namespace nemosand {
namespace {
namespace fs = std::filesystem;
constexpr std::uint64_t kRows = 768022850;
constexpr std::size_t kOffset = 192;

Json Read(const fs::path& path) {
  const auto length = fs::file_size(path);
  if (!length || length > 1048576)
    throw std::invalid_argument("NemoSand: invalid JSON size: " +
                                path.string());
  std::ifstream file(path, std::ios::binary);
  std::string bytes(static_cast<std::size_t>(length), '\0');
  if (!file.read(bytes.data(), static_cast<std::streamsize>(bytes.size())))
    throw std::runtime_error("NemoSand: cannot read " + path.string());
  return gufo::json::parse(bytes);
}

void Expect(const Json& obj, const char* name, std::uint64_t expected) {
  if (Unsigned(Field(obj, name), name) != expected)
    throw std::invalid_argument(std::string("NemoSand: expected ") + name +
                                "=" + std::to_string(expected));
}

Buckets Metadata(const Json& meta) {
  Expect(meta, "engram_ne0", kWidth);
  Expect(meta, "engram_ne1", kRows);
  Expect(meta, "engram_ggml_type", 8);
  Expect(meta, "engram_data_offset", kOffset);
  Expect(meta, "engram_row_bytes", kStride);
  Expect(meta, "n_cols_per_layer", 24);
  Expect(meta, "heads_per_ngram", 8);
  Expect(meta, "ngram_size", 4);
  Expect(meta, "engram_pad_token_id", 2);
  Expect(meta, "token_map_size", 129280);
  Buckets b{};
  auto load = [&](const char* name, auto& dest) {
    const auto& values = Field(meta, name).items();
    if (values.size() != dest.size() * 2)
      throw std::invalid_argument(std::string("NemoSand: unexpected length: ") +
                                  name);
    using T = typename std::decay_t<decltype(dest)>::value_type;
    for (std::size_t i = 0; i < dest.size(); ++i) {
      const auto value = Unsigned(values[i], name);
      if (value > std::numeric_limits<T>::max())
        throw std::invalid_argument(std::string("NemoSand: overflow: ") + name);
      dest[i] = static_cast<T>(value);
    }
  };
  load("layer_multipliers_u64", b.multiplier);
  load("head_offsets", b.offset);
  load("head_vocab_sizes", b.size);
  b.Validate(kRows);
  if (b.offset.back() + b.size.back() != 384006168)
    throw std::invalid_argument("NemoSand: unexpected slot 0 length");
  return b;
}

// The preparation tool hashes the full table once. Never force a 209 GB
// sequential read during startup. Deploy the verified assets read-only.
std::string CheckAsset(const Json& receipt, const char* name,
                       const fs::path& p) {
  const auto& file = Field(receipt, name);
  Expect(file, "size", fs::file_size(p));
  using namespace std::chrono;
  const auto modified = file_clock::to_sys(fs::last_write_time(p));
  const auto ns =
      duration_cast<nanoseconds>(modified.time_since_epoch()).count();
  Expect(file, "mtime_ns", static_cast<std::uint64_t>(ns));
  const std::string hash = Field(file, "sha256").str();
  if (hash.size() != 64 ||
      hash.find_first_not_of("0123456789abcdef") != std::string::npos)
    throw std::invalid_argument("NemoSand: invalid digest for " + p.string());
  if (std::string_view(name) == "engram") {
    if (hash !=
            "680e0703d38e42d4f9c5eba5fc73b2e49e0789105a59a2b7357c900913c36e2"
            "4" ||
        p.filename() != Field(file, "basename").str())
      throw std::invalid_argument("NemoSand: unexpected Engram table");
  } else if (gufo::crypto::Sha256FileHex(p) != hash) {
    throw std::invalid_argument("NemoSand: modified asset " + p.string());
  }
  return ":" + hash;
}
}  // namespace

Assets::Assets(const std::string& path) {
  settings = ParseSettings(Read(path));
  const fs::path dir = settings.adapter_dir;
  const auto receipt = Read(path + ".assets.json");
  identity = settings.Key();
  identity += CheckAsset(receipt, "engram", settings.engram);
  identity += CheckAsset(receipt, "vocab", settings.vocab);
  for (const char* name :
       {"ds41_engram_meta.json", "ds41_token_map.bin",
        "adapter_m4mx_slot0_kv_f16.bin", "adapter_m4mx_slot0_gate_f32.bin"})
    identity += CheckAsset(receipt, name, dir / name);
  buckets = Metadata(Read(dir / "ds41_engram_meta.json"));
  vocab = std::make_unique<Vocab>(settings.vocab,
                                  (dir / "ds41_token_map.bin").string());

  auto& mapping = table_.file;
  std::string why;
  if (!mapping.Open(settings.engram, gufo::platform::MapHint::kNone, &why))
    throw std::runtime_error("NemoSand: cannot map " + settings.engram + ": " +
                             why);
  if (mapping.size != kOffset + kStride * kRows)
    throw std::invalid_argument("NemoSand: wrong Engram table length");
  // Hashed 272-byte rows are scattered across the table. Avoid fetching a
  // sequential window on every fault, without changing other model mappings.
  if (::madvise(mapping.data, mapping.size, MADV_RANDOM) != 0)
    std::perror("NemoSand: cannot disable Engram readahead");
  auto header =
      gufo::core::GgufReader::OpenMemory(mapping.data, mapping.size, &why);
  if (!header)
    throw std::invalid_argument("NemoSand: Engram GGUF: " + why);
  const auto* tensor = header->FindTensor("per_layer_token_embd.weight");
  const auto* start = static_cast<const std::uint8_t*>(mapping.data) + kOffset;
  if (!tensor || header->GetTensorCount() != 1 ||
      tensor->type != gufo::core::GgmlType::kQ8_0 ||
      tensor->dimensions != std::vector<std::uint64_t>{kWidth, kRows} ||
      tensor->size_bytes != kStride * kRows || tensor->data != start)
    throw std::invalid_argument(
        "NemoSand: unexpected Engram tensor type/shape/offset");
  cache = std::make_unique<RowCache>(std::span(start, tensor->size_bytes));
}

}  // namespace nemosand

// Qwen4's detached PLE table has a tensor but no hash metadata.
#include <array>
#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

#include "src/families/qwen/qwen4exp_model/ngram.hpp"
#include "src/formats/gguf/cpp/gguf_reader.hpp"
#include "tests/fixtures/gguf_builder.hpp"
#include "tests/support/doctest.hpp"
#include "tests/support/temporary_directory.hpp"

namespace {
using gufo::core::GgufReader;
using gufo::models::qwen4exp::NgramTable;
using gufo::test_fixture::GgufBuilder;

std::vector<std::uint8_t> Trunk() {
  GgufBuilder b;
  b.AddMetadataString("general.architecture", "qwen4exp");
  const auto field = [&](const std::string& key, std::uint32_t value) {
    b.AddMetadataUint32("qwen4exp." + key, value);
  };
  const auto array = [&](const std::string& key,
                         const std::vector<std::uint64_t>& values) {
    b.AddMetadataArray<std::uint64_t>(
        "qwen4exp." + key, gufo::core::GgufValueType::kUint64, values);
  };
  field("block_count", 40);
  field("embedding_length", 2048);
  field("context_length", 4096);
  b.AddMetadataFloat32("qwen4exp.attention.layer_norm_rms_epsilon", 1e-6F);
  b.AddMetadataFloat32("qwen4exp.rope.freq_base", 1e7F);
  field("hyper_connection.count", 4);
  field("hyper_connection.low_rank", 256);
  field("full_attention_interval", 4);
  field("attention.head_count", 16);
  field("attention.head_count_kv", 2);
  field("attention.key_length", 256);
  field("rope.dimension_count", 64);
  field("attention.indexer.head_count", 4);
  field("attention.indexer.key_length", 128);
  field("attention.indexer.top_k", 2048);
  field("ssm.conv_kernel", 4);
  field("ssm.state_size", 128);
  field("ssm.group_count", 16);
  field("ssm.time_step_rank", 32);
  field("ssm.inner_size", 4096);
  field("expert_count", 256);
  field("expert_used_count", 8);
  field("expert_feed_forward_length", 512);
  field("expert_shared_feed_forward_length", 512);
  array("rope.dimension_sections", {11, 11, 10, 0});
  std::vector<std::uint64_t> ratios(40, 0);
  for (std::size_t i = 3; i < ratios.size(); i += 4)
    ratios[i] = 4;
  array("attention.compress_ratios", ratios);
  field("ple.ngram_size", 3);
  field("ple.heads_per_ngram", 8);
  field("ple.conv_kernel", 4);
  field("ple.eos_token_id", 248044);
  field("ple.image_token_id", 248056);
  field("embedding_length_per_layer_input", 128);
  array("ple.layers", {1});
  array("ple.layer_multipliers", {3, 5, 7});
  array("ple.head_offsets",
        {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15});
  array("ple.head_vocab_sizes", std::vector<std::uint64_t>(16, 1));
  return b.Build(0);
}

TEST_CASE("Detached Qwen4 PLE uses the trunk hash ranges") {
  const auto bytes = Trunk();
  std::string error;
  INFO(error);
  const auto model = GgufReader::OpenMemory(bytes.data(), bytes.size(), &error);
  REQUIRE(model != nullptr);
  TemporaryDirectory temp("qwen4-ple");
  const auto path = (temp.path() / "table.gguf").string();
  GgufBuilder b;
  b.AddMetadataString("general.architecture", "qwen4exp");
  std::uint64_t width = 128;
  std::uint64_t rows = 17;  // 16 addressed rows, one padding row.
  bool valid = false;
  SUBCASE("compact Q8_0 table with padding") {
    valid = true;
  }
  SUBCASE("missing the last head") {
    rows = 15;
  }
  SUBCASE("wrong head width") {
    width = 160;
  }
  SUBCASE("partial hash metadata") {
    b.AddMetadataUint32("qwen4exp.ple.ngram_size", 3);
  }
  b.AddTensor("per_layer_token_embd.weight", {width, rows},
              gufo::core::GgmlType::kQ8_0, 0);
  auto data = b.Build(0);
  if (valid) {
    // First block of row 15 has scale 1 (F16) and first value 7.
    auto* row = data.data() + data.size() - 2 * 4 * 34;
    row[0] = 0;
    row[1] = 0x3c;
    row[2] = 7;
  }
  {
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(data.data()), data.size());
    REQUIRE(out.good());
  }
  auto reader = GgufReader::OpenFile(path, &error);
  REQUIRE(reader != nullptr);
  auto table = NgramTable::Open(*reader, *model, &error);
  if (!valid) {
    CHECK(table == nullptr);
    CHECK(error.find("incompatible PLE sidecar") != std::string::npos);
    return;
  }
  REQUIRE(table != nullptr);
  reader.reset();
  std::array<float, 128> out{};
  REQUIRE(table->Read(std::array<std::uint32_t, 1>{15}, out));
  CHECK(out.front() == 7.0F);
}
}  // namespace

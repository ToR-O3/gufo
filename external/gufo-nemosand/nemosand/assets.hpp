#pragma once

#include <gufo/ext/platform/mapped_file.hpp>
#include <memory>
#include <string>

#include "nemosand/rows.hpp"
#include "nemosand/vocab.hpp"

namespace nemosand {

class Assets {
public:
  explicit Assets(const std::string& path);
  Assets(const Assets&) = delete;
  Assets& operator=(const Assets&) = delete;

  Settings settings;
  std::string identity;
  Buckets buckets;
  std::unique_ptr<Vocab> vocab;

private:
  struct Mapping {
    gufo::platform::RawMappedFile file;
    ~Mapping() { file.Close(); }
  } table_;

public:
  std::unique_ptr<RowCache> cache;
};

}  // namespace nemosand

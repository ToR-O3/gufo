#pragma once

#include <algorithm>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <string_view>

#include "nemochonk_engine.hpp"
#include "nemosand/engram.hpp"

namespace nemosand {

// Used only by the external module's four model checks. No environment or
// process-wide defaults. Keep the existing tool arguments intact.
class TestEngram {
public:
  TestEngram(int& argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
      if (std::string_view(argv[i]) != "--nemosand-config")
        continue;
      if (i + 1 >= argc || argv[i + 1][0] == '\0' || !path_.empty())
        throw std::invalid_argument("missing or duplicate --nemosand-config");
      path_ = argv[i + 1];
      std::move(argv + i + 2, argv + argc + 1, argv + i);
      argc -= 2;
      --i;
    }
  }

  gufo::models::nemochonk::ExpertStreaming Streaming(
      gufo::models::nemochonk::ExpertStreaming options = {}) const {
    if (!path_.empty())
      options.engram_bytes = Projection::DeviceBytes();
    return options;
  }

  void Install(gufo::models::nemochonk::Engine& engine) {
    if (path_.empty())
      return;
    std::string error;
    std::shared_ptr<const ::nemochonk::text::Tokenizer> tok =
        ::nemochonk::text::Tokenizer::CreateFromGguf(engine.reader(), &error);
    if (!tok)
      throw std::runtime_error("NemoSand test tokenizer: " + error);
    auto sand = std::make_unique<Engram>(path_, std::move(tok),
                                         engine.config().rms_eps);
    sand->report = &report_;
    engine.InstallEngram(std::move(sand));
    installed_ = true;
  }

  ~TestEngram() {
    if (!installed_)
      return;
    const char* names[] = {"input", "thinking", "answer"};
    std::size_t seen = 0;
    for (std::size_t i = 0; i < 3; ++i) {
      const auto a = report_.direct[i], b = report_.proposed[i],
                 c = report_.kept[i];
      seen += a.selected + b.selected;
      std::fprintf(stderr,
                   "NemoSand %s selected/fired: direct=%zu/%zu verify=%zu/%zu "
                   "kept=%zu/%zu\n",
                   names[i], a.selected, a.fired, b.selected, b.fired,
                   c.selected, c.fired);
    }
    if (!seen)
      std::fprintf(
          stderr, "NemoSand: NO eligible positions; injection not exercised\n");
  }

private:
  std::string path_;
  GateReport report_;
  bool installed_{};
};

}  // namespace nemosand

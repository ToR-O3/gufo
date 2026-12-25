#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

#include "nemosand/settings.hpp"

namespace nemosand {

// Lifetime totals for one session. Gufo subtracts the start-of-request
// snapshot. Every lookup is a row-cache hit or a read of the mapped table.
struct RowStats {
  std::uint64_t rows{}, hits{};
  void Add(std::size_t positions, std::uint64_t cache_hits) {
    rows += positions * 24;
    hits += cache_hits;
  }
};

// Gate observations are only collected by the model checks. Keep physical
// verification rows until Accept resolves the path, including the sibling.
struct GateEvent {
  Region region{};
  bool selected{}, fired{};
};

struct GateReport {
  struct Count {
    std::size_t selected{}, fired{};
    void Add(GateEvent event) {
      selected += event.selected;
      fired += event.fired;
    }
  };
  using Counts = std::array<Count, 3>;
  Counts direct{}, proposed{}, kept{};

  void Record(std::vector<GateEvent>& pending, GateEvent event, bool verify) {
    const auto index = static_cast<std::size_t>(event.region);
    if (!verify) {
      direct[index].Add(event);
      return;
    }
    proposed[index].Add(event);
    pending.push_back(event);
  }

  void Accept(std::vector<GateEvent>& pending, std::size_t count,
              bool alternate = false) {
    if (count > pending.size() || (alternate && pending.size() != 4))
      throw std::logic_error(
          "NemoSand: gate trace does not match verification");
    for (std::size_t i = 0; i < count; ++i) {
      const auto event = pending[alternate && i + 1 == count ? 3 : i];
      kept[static_cast<std::size_t>(event.region)].Add(event);
    }
    pending.clear();
  }
};

}  // namespace nemosand

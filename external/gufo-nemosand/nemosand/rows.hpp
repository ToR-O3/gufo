#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <exception>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <semaphore>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

#include "nemosand/settings.hpp"

namespace nemosand {

// One byte per known input position. The committed ID history stays in Session.
// Rewind before a new pass. An accepted alternate changes the token at dst.
class Regions {
public:
  void Rewind(std::size_t pos) {
    if (after_.size() > pos)
      after_.resize(pos);
  }
  void Extend(std::span<const std::int32_t> ids) {
    if (ids.size() < after_.size())
      throw std::logic_error("NemoSand: phase history ahead of tokens");
    while (after_.size() < ids.size()) {
      const auto i = after_.size();
      after_.push_back(NextRegion(Before(i), ids[i]));
    }
  }
  Region Before(std::size_t position) const {
    return position == 0 ? Region::Input : after_.at(position - 1);
  }

private:
  std::vector<Region> after_;
};

// The row's ID is always physical. For the last alternate the prefix ends
// immediately after a (mode 1) or d0 (mode 2), excluding its siblings.
inline std::size_t Prefix(std::size_t start, std::size_t row, int tree) {
  if (tree < 0 || tree > 2 || (tree && row > 3))
    throw std::invalid_argument("NemoSand: bad tree");
  return start + ((tree && row == 3) ? static_cast<std::size_t>(tree) : row);
}

template<class Tokenizer>
std::string Window(std::span<const std::int32_t> ids, std::size_t prefix,
                   std::int32_t current, const Tokenizer& tok) {
  if (prefix > ids.size())
    throw std::logic_error("NemoSand: missing prefix");
  const auto boundary = [&](std::int32_t id) {
    if (id < 1000)
      return true;
    const auto index = static_cast<std::uint32_t>(id);
    if (index >= tok.VocabSize())
      throw std::out_of_range("NemoSand: invalid input token");
    return tok.IsSpecial(index);
  };
  if (boundary(current))
    return {};
  auto begin = prefix;
  while (begin && prefix - begin < 7 && !boundary(ids[begin - 1]))
    --begin;
  std::string text;
  for (auto i = begin; i < prefix; ++i)
    text.append(tok.TokenBytes(static_cast<std::uint32_t>(ids[i])));
  text.append(tok.TokenBytes(static_cast<std::uint32_t>(current)));
  // A fixed window can start inside a byte-fallback character.
  std::size_t skip = 0;
  while (skip < text.size() && (text[skip] & 0xc0) == 0x80)
    ++skip;
  if (skip)
    text.erase(0, skip);
  return text;
}

// Inspect the final code point only, without repairing or reading ahead.
inline bool CompleteEnd(std::string_view text) {
  if (text.empty())
    return false;
  auto i = text.size() - 1;
  while (i && text.size() - i < 4 && (text[i] & 0xc0) == 0x80)
    --i;
  const auto lead = static_cast<unsigned char>(text[i]);
  if (lead < 0x80)
    return i + 1 == text.size();
  if (lead < 0xc2 || lead > 0xf4)
    return false;
  if (text.size() - i != (lead < 0xe0 ? 2u : lead < 0xf0 ? 3u : 4u))
    return false;
  // RFC 3629 excludes overlongs, surrogates and values above U+10FFFF.
  const auto second = static_cast<unsigned char>(text[i + 1]);
  return !(lead == 0xe0 && second < 0xa0) &&
         !(lead == 0xed && second >= 0xa0) &&
         !(lead == 0xf0 && second < 0x90) && !(lead == 0xf4 && second > 0x8f);
}

using Ids = std::array<std::uint64_t, 4>;
using Rows = std::array<std::uint32_t, 24>;
struct Buckets {
  Ids multiplier;
  Rows offset, size;
  void Validate(std::uint64_t count) const {
    std::uint64_t next = 0;
    for (std::size_t c = 0; c < 24; ++c) {
      if (offset[c] != next || !size[c] || next + size[c] > count)
        throw std::invalid_argument("NemoSand: invalid bucket " +
                                    std::to_string(c));
      next += size[c];
    }
  }

  Rows Select(const Ids& ids, std::optional<std::uint64_t> seed) const {
    Rows selected{};
    std::uint64_t h = ids[0] * multiplier[0];
    for (std::size_t c = 0; c < selected.size(); ++c) {
      if (c % 8 == 0) {
        const auto j = 1 + c / 8;
        h ^= ids[j] * multiplier[j];
      }
      auto local = h % size[c];
      if (seed) {
        // NemoSand 8daeed47 nc_shuffle_in_bucket, adapter slot zero.
        auto x = local + 0x9e3779b97f4a7c15ULL * (*seed * 64 + c + 1);
        x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
        x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
        local = (x ^ (x >> 31)) % size[c];
      }
      selected[c] = offset[c] + static_cast<std::uint32_t>(local);
    }
    return selected;
  }
};

inline constexpr std::size_t kWidth = 256, kStride = 272;
using Decoded = std::array<float, kWidth>;

// Direct-mapped cache, owned by one mapped asset under the engine lock.
class RowCache {
public:
  explicit RowCache(std::span<const std::uint8_t> payload,
                    std::size_t capacity = 131072)
      : payload_(payload), slots_(capacity) {
    if (!capacity || payload.empty() || payload.size() % kStride)
      throw std::invalid_argument("NemoSand: Q8_0 table size");
  }
  RowCache(const RowCache&) = delete;
  RowCache& operator=(const RowCache&) = delete;
  const Decoded& Read(std::uint32_t row) { return Lookup(row, hits, misses); }

  struct Request {
    std::uint32_t row;
    float* dst;
  };

  // Only the engine thread submits work. All accesses to a given cache
  // slot run in input order on one worker, including tag collisions.
  void Gather(std::span<const Request> requests,
              const std::function<void()>& overlap = {}) {
    // Budget readers from likely misses, not the total number of rows.
    // This estimate is only for scheduling. Lookup checks the actual tag.
    const auto serial = [&] {
      if (overlap)
        overlap();
      for (const auto& r : requests) {
        const auto& v = Read(r.row);
        std::copy(v.begin(), v.end(), r.dst);
      }
    };
    constexpr std::size_t kReaders = 96, kRowsPerReader = 4;
    std::size_t cold = 0;
    for (const auto& r : requests)
      if (slots_[r.row % slots_.size()].tag != r.row &&
          ++cold == kReaders * kRowsPerReader)
        break;
    if (cold <= kRowsPerReader)
      return serial();
    // A single decode or verify step cannot hide a long queue per reader.
    const auto per_reader = requests.size() <= 96 ? 1u : kRowsPerReader;
    const auto n = (cold + per_reader - 1) / per_reader;
    while (workers_.size() < n) {
      try {
        workers_.push_back(std::make_unique<Worker>(*this));
      } catch (const std::system_error&) {
        // A host may restrict thread creation. Keep the serial path usable.
        return serial();
      }
    }
    // Keep colliding tags in input order but let another reader take
    // the next group while this reader is waiting for a page fault.
    const auto groups = n * 16;
    if (jobs_.size() < groups)
      jobs_.resize(groups);
    for (std::size_t i = 0; i < groups; ++i)
      jobs_[i].clear();
    for (auto r : requests)
      jobs_[r.row % slots_.size() % groups].push_back(r);
    groups_ = groups;
    next_.store(0, std::memory_order_relaxed);
    for (std::size_t i = 0; i < n; ++i)
      workers_[i]->start.release();
    // Workers own pointers into the caller's input buffer until drained,
    // even when submitting the independent first block fails.
    std::exception_ptr error;
    try {
      if (overlap)
        overlap();
    } catch (...) {
      error = std::current_exception();
    }
    for (std::size_t i = 0; i < n; ++i) {
      auto& w = *workers_[i];
      w.done.acquire();
      hits += w.hits;
      misses += w.misses;
      if (w.error && !error)
        error = w.error;
    }
    if (error)
      std::rethrow_exception(error);
  }
  std::uint64_t hits{}, misses{};

private:
  struct Worker {
    std::binary_semaphore start{0}, done{0};
    std::uint64_t hits{}, misses{};
    std::exception_ptr error;
    bool stop{};
    std::thread thread;
    explicit Worker(RowCache& cache)
        : thread([this, &cache] {
            for (;;) {
              start.acquire();
              if (stop)
                return;
              hits = misses = 0;
              error = nullptr;
              try {
                for (;;) {
                  const auto group =
                      cache.next_.fetch_add(1, std::memory_order_relaxed);
                  if (group >= cache.groups_)
                    break;
                  for (auto r : cache.jobs_[group]) {
                    const auto& v = cache.Lookup(r.row, hits, misses);
                    std::copy(v.begin(), v.end(), r.dst);
                  }
                }
              } catch (...) {
                error = std::current_exception();
              }
              done.release();
            }
          }) {}
    ~Worker() {
      stop = true;
      start.release();
      thread.join();
    }
  };

  const Decoded& Lookup(std::uint32_t row, std::uint64_t& hit_count,
                        std::uint64_t& miss_count) {
    if (row >= payload_.size() / kStride)
      throw std::out_of_range("NemoSand: Q8_0 row out of range");
    auto& slot = slots_[row % slots_.size()];
    if (slot.tag == row) {
      ++hit_count;
      return slot.values;
    }
    slot.tag = invalid;
    const auto* p = payload_.data() + kStride * row;
    for (std::size_t block = 0; block < 8; ++block, p += 34) {
      _Float16 half;
      std::memcpy(&half, p, 2);
      const auto scale = static_cast<float>(half);
      if (!std::isfinite(scale))
        throw std::invalid_argument("NemoSand: invalid Q8_0 scale");
      for (std::size_t j = 0; j < 32; ++j)
        slot.values[32 * block + j] =
            scale * static_cast<float>(std::bit_cast<std::int8_t>(p[j + 2]));
    }
    slot.tag = row;
    ++miss_count;
    return slot.values;
  }

  static constexpr auto invalid = std::numeric_limits<std::uint32_t>::max();
  struct Slot {
    std::uint32_t tag{invalid};
    Decoded values;
  };
  std::span<const std::uint8_t> payload_;
  std::vector<Slot> slots_;
  std::vector<std::vector<Request>> jobs_;
  std::size_t groups_{};
  std::atomic<std::size_t> next_{};
  std::vector<std::unique_ptr<Worker>> workers_;
};

}  // namespace nemosand

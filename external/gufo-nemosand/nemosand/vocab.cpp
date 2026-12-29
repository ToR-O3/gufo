#include "nemosand/vocab.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

#include "text/nemochonk_unicode.hpp"

namespace nemosand {
namespace {
namespace uc = ::nemochonk::text::unicode;

// joyai-llm split order from Gufo's deepseek41flash/runtime/tokenizer.cpp.
// Store byte offsets so an incomplete UTF-8 sequence or NUL survives intact.
enum Class : unsigned {
  Letter = 1,
  Mark = 2,
  Number = 4,
  Symbol = 8,
  Space = 16,
  Newline = 32,
  Japanese = 64,
  AsciiPunct = 128,
  AsciiLetter = 256,
  Blank = 512
};

unsigned Classify(char32_t cp) {
  if (cp > 0x10ffff)
    return 0;
  if (cp == '\r' || cp == '\n')
    return Space | Newline;
  if (cp == ' ')
    return Space | Blank;
  const auto code = uc::Lookup(cp);
  const auto cat = uc::CategoryOf(code);
  unsigned flags = 0;
  if (uc::IsSpaceCode(code))
    flags = Space;
  else if (cat >= uc::kLu && cat <= uc::kLl)
    flags = cp < 128 ? Letter | AsciiLetter : Letter;
  else if (cat == uc::kMark)
    flags = Mark;
  else if (cat == uc::kNumber)
    flags = Number;
  else if (detail::PunctOrSymbol(cp))
    flags = cp < 128 ? Symbol | AsciiPunct : Symbol;
  if ((cp >= 0x4e00 && cp <= 0x9fa5) || (cp >= 0x3040 && cp <= 0x30ff))
    flags |= Japanese;
  return flags;
}

// Each stage isolates its matches, passing matches and gaps separately to
// the next stage. In particular a leading space cannot absorb a CJK run.
template<class Emit>
void Split(std::string_view bytes, const Emit& emit) {
  struct Char {
    std::size_t offset;
    unsigned flags;
  };
  std::vector<Char> chars;
  chars.reserve(bytes.size() + 1);
  for (std::size_t at = 0; at < bytes.size();) {
    const auto d = uc::DecodeUtf8(bytes, at);
    chars.push_back({at, Classify(d.cp)});
    at += d.len;
  }
  chars.push_back({bytes.size(), 0});
  const auto main_split = [&](std::size_t start, std::size_t end) {
    const auto has = [&](std::size_t i, unsigned mask) {
      return i < end && (chars[i].flags & mask);
    };
    const auto run = [&](std::size_t i, unsigned mask) {
      while (has(i, mask))
        ++i;
      return i;
    };
    const auto match = [&](std::size_t i) {
      if (has(i, AsciiPunct) && has(i + 1, AsciiLetter))
        return run(i + 1, AsciiLetter);
      if (!has(i, Newline | Letter | Symbol) && has(i + 1, Letter | Mark))
        return run(i + 1, Letter | Mark);
      if (has(i, Letter | Mark))
        return run(i, Letter | Mark);
      const auto p = has(i, Blank) && has(i + 1, Symbol) ? i + 1 : i;
      if (has(p, Symbol))
        return run(run(p, Symbol), Newline);
      if (!has(i, Space))
        return i;
      const auto z = run(i, Space);
      for (auto j = z; j > i; --j)
        if (has(j - 1, Newline))
          return j;
      return z < end && z > i + 1 ? z - 1 : z;
    };
    const auto flush = [&](std::size_t next) {
      if (start < next)
        emit(bytes.substr(chars[start].offset,
                          chars[next].offset - chars[start].offset));
      start = next;
    };
    for (auto i = start; i < end;) {
      const auto next = match(i);
      if (next == i) {
        ++i;
        continue;
      }
      flush(i);
      flush(next);
      i = next;
    }
    flush(end);
  };
  // Number and Japanese ranges are disjoint. Digits group by at most three.
  for (std::size_t i = 0; i + 1 < chars.size();) {
    const auto cls = chars[i].flags & (Number | Japanese);
    std::size_t j = i + 1;
    while (j + 1 < chars.size() &&
           (chars[j].flags & (Number | Japanese)) == cls &&
           (cls != Number || j - i < 3))
      ++j;
    main_split(i, j);
    i = j;
  }
}

std::uint64_t Pair(std::uint32_t a, std::uint32_t b) {
  return (std::uint64_t{a} << 32) | b;
}
}  // namespace

Vocab::Vocab(std::span<const std::string_view> tokens,
             std::span<const std::string_view> merges,
             std::vector<std::int64_t> token_map)
    : map_(std::move(token_map)) {
  if (tokens.size() < 256 || tokens.size() != map_.size() || map_[2] < 0 ||
      tokens.size() > UINT32_MAX || merges.size() > UINT32_MAX)
    throw std::invalid_argument("NemoSand: invalid vocabulary or padding");
  std::unordered_map<std::string_view, std::uint32_t> ids;
  ids.reserve(tokens.size());
  for (std::size_t i = 0; i < tokens.size(); ++i)
    ids.emplace(tokens[i], static_cast<std::uint32_t>(i));

  // GPT-2 byte alphabet. A space in a merge field separates the two
  // spellings; a space in raw input is represented by U+0120 instead.
  unsigned extra = 256;
  for (unsigned b = 0; b < 256; ++b) {
    const unsigned cp =
        (b >= 33 && b <= 126) || (b >= 161 && b <= 172) || b >= 174 ? b
                                                                    : extra++;
    std::string s;
    if (cp < 128)
      s.push_back(static_cast<char>(cp));
    else {
      s.push_back(static_cast<char>(192 | (cp >> 6)));
      s.push_back(static_cast<char>(128 | (cp & 63)));
    }
    const auto it = ids.find(s);
    if (it == ids.end())
      throw std::invalid_argument("NemoSand: missing byte token " +
                                  std::to_string(b));
    bytes_[b] = it->second;
  }
  merges_.reserve(merges.size());
  for (std::size_t i = 0; i < merges.size(); ++i) {
    const auto m = merges[i];
    const auto p = m.find(' ');
    if (p == m.npos || p == 0 || p + 1 == m.size() ||
        m.find(' ', p + 1) != m.npos)
      throw std::invalid_argument("NemoSand: malformed merge " +
                                  std::to_string(i));
    const auto l = m.substr(0, p), r = m.substr(p + 1);
    const auto a = ids.find(l), b = ids.find(r);
    const auto c = ids.find(std::string(l).append(r));
    if (a == ids.end() || b == ids.end() || c == ids.end())
      throw std::invalid_argument("NemoSand: missing merge symbol " +
                                  std::to_string(i));
    merges_.emplace(Pair(a->second, b->second),
                    Merge{static_cast<std::uint32_t>(i), c->second});
  }
}

std::optional<Vocab::Ids> Vocab::Tail(std::string_view bytes) const {
  Ids out;
  const auto pad = static_cast<std::uint64_t>(map_[2]);
  out.fill(pad);
  bool valid = false;
  std::vector<std::uint32_t> piece;
  Split(bytes, [&](std::string_view raw) {
    piece.clear();
    for (unsigned char b : raw)
      piece.push_back(bytes_[b]);
    // Merge only the lowest-ranked adjacent pair, resolving ties to the
    // left. Unlike Tekken, a whole-piece vocabulary hit is not a shortcut.
    while (piece.size() > 1) {
      Merge best{UINT32_MAX, 0};
      std::size_t right = 0;
      for (std::size_t j = 1; j < piece.size(); ++j) {
        const auto it = merges_.find(Pair(piece[j - 1], piece[j]));
        if (it != merges_.end() && it->second.rank < best.rank) {
          best = it->second;
          right = j;
        }
      }
      if (!right)
        break;
      piece[right - 1] = best.result;
      piece.erase(piece.begin() + static_cast<std::ptrdiff_t>(right));
    }
    for (auto id : piece) {
      valid = map_[id] >= 0;
      if (!valid) {
        out.fill(pad);
        continue;
      }
      std::move_backward(out.begin(), out.end() - 1, out.end());
      out[0] = static_cast<std::uint64_t>(map_[id]);
    }
  });
  return valid ? std::optional{out} : std::nullopt;
}
}  // namespace nemosand

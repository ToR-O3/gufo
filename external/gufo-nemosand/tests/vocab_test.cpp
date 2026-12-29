#include "nemosand/vocab.hpp"

#include <cassert>
#include <iostream>
#include <numeric>
#include <stdexcept>
#include <utility>

#include "nemosand/batch.hpp"

namespace {
std::string Alphabet(unsigned b) {
  // Independent ranges for GPT-2 whitespace and non-printable bytes.
  const unsigned cp = b <= 32                ? 256 + b
                      : b >= 127 && b <= 160 ? 289 + b - 127
                      : b == 173             ? 323
                                             : b;
  if (cp < 128)
    return {static_cast<char>(cp)};
  return {static_cast<char>(0xc0 + cp / 64), static_cast<char>(0x80 + cp % 64)};
}
}  // namespace

int main() {
  using nemosand::Vocab;
  std::vector<std::string> words, ranks;
  for (unsigned i = 0; i != 256; ++i)
    words.push_back(Alphabet(i));
  const auto add = [&](unsigned l, unsigned r) -> unsigned {
    ranks.push_back(words[l] + " " + words[r]);
    words.push_back(words[l] + words[r]);
    return static_cast<unsigned>(words.size() - 1);
  };
  const auto bc = add('b', 'c');
  const auto ab = add('a', 'b');
  const auto aa = add('a', 'a');
  const auto x12 = add('1', '2');
  const auto x123 = add(x12, '3');
  add(x123, '4');  // a fourth digit starts a new piece
  const auto ja2 = add(0xe3, 0x81);
  const auto ja = add(ja2, 0x82);
  add(ja, 'a');  // CJK and Latin split
  const auto blank = add(' ', 'a');
  add(' ', blank);
  const auto path = add('/', 'a');
  const auto punct = add('!', '\n');
  const auto owl = add(add(add(0xf0, 0x9f), 0xa6), 0x89);
  const auto bird = add(owl, '\n');
  words.emplace_back("abc");  // not reachable by merges
  std::vector<std::string_view> tokens(words.begin(), words.end());
  std::vector<std::string_view> merges(ranks.begin(), ranks.end());
  std::vector<std::int64_t> map(tokens.size());
  std::iota(map.begin(), map.end(), 0);
  map[2] = 1000;
  map['x'] = -1;
  map['z'] = 42;
  const Vocab v(tokens, merges, map);
  constexpr std::uint64_t p = 1000;
  assert(!v.Tail(""));
  assert(!v.Tail("abx"));
  assert((v.Tail("abxz") == Vocab::Ids{42, p, p, p}));
  assert((v.Tail("abc") == Vocab::Ids{bc, 'a', p, p}));
  assert((v.Tail("ab") == Vocab::Ids{ab, p, p, p}));
  assert((v.Tail("aaa") == Vocab::Ids{'a', aa, p, p}));
  assert((v.Tail("1234") == Vocab::Ids{'4', x123, p, p}));
  assert((v.Tail("123123") == Vocab::Ids{x123, x123, p, p}));
  assert((v.Tail("あa") == Vocab::Ids{'a', ja, p, p}));
  assert((v.Tail("\xe3\x81") == Vocab::Ids{ja2, p, p, p}));
  assert((v.Tail("\x81\x82") == Vocab::Ids{0x82, 0x81, p, p}));
  assert((v.Tail(std::string_view("a\0z", 3)) == Vocab::Ids{42, 0, 'a', p}));
  assert((v.Tail("0123456") == Vocab::Ids{'6', '5', '4', '3'}));
  assert((v.Tail("  a") == Vocab::Ids{blank, ' ', p, p}));
  assert((v.Tail("/a") == Vocab::Ids{path, p, p, p}));
  assert((v.Tail("!\n") == Vocab::Ids{punct, p, p, p}));
  assert((v.Tail("🦉\n") == Vocab::Ids{bird, p, p, p}));
  // Keep byte fragments in the window, but never fetch a partial character.
  using namespace nemosand;
  struct Bytes {
    std::string_view text;
    unsigned VocabSize() const { return 2000; }
    bool IsSpecial(unsigned) const { return false; }
    std::string_view TokenBytes(unsigned i) const {
      return text.substr(i - 1000, 1);
    }
  };
  Buckets buckets{{7, 2, 13, 3}, {}, {}};
  std::vector<std::uint8_t> table(120 * kStride);
  for (unsigned i = 0; i < 24; ++i) {
    buckets.offset[i] = 5 * i;
    buckets.size[i] = 5;
  }
  for (unsigned i = 0; i < 120; ++i) {
    table[i * kStride + 1] = 0x3c;
    table[i * kStride + 2] = i;
  }
  RowCache cache(table, 12);
  Settings settings;
  settings.common = {0.8f, 0.05f};
  assert(settings.Key().starts_with("nemosand:v3:"));
  for (std::string_view text : {"é", "車", "🍵", "あ"}) {
    Bytes tok{text};
    Regions regions;
    Batch batch;
    std::vector<std::int32_t> history;
    for (std::size_t i = 0; i < text.size(); ++i) {
      history.push_back(1000 + i);
      regions.Extend(history);
      const bool last = i + 1 == text.size();
      auto before = cache.hits + cache.misses;
      assert(batch.Prepare(settings, tok, v, buckets, cache, regions, history,
                           i, 0, 1, 0, false) == (last ? 1u : 0u));
      assert(cache.hits + cache.misses - before == (last ? 24u : 0u));
      assert(batch.alpha[0] == (last ? 0.8f : 0.0f));
    }
    auto expected = buckets.Select(v.Tail(text).value(), std::nullopt);
    for (unsigned c = 0; c < 24; ++c)
      assert(batch.input[c * kWidth] == expected[c]);
    auto final = batch.input;
    assert(batch.Prepare(settings, tok, v, buckets, cache, regions, history, 0,
                         0, text.size(), 0, true) == 1);
    assert(std::equal(final.begin(), final.end(),
                      batch.input.end() - Batch::kInput));
    assert(batch.alpha.back() == 0.8f);
  }
  assert(CompleteEnd("\x81\x82"
                     "a") &&
         CompleteEnd(std::string_view("a\0", 2)));
  assert(!CompleteEnd("\x81\x82") && !CompleteEnd("a\xf5\x80\x80\x80"));
  const Bytes edge{"車abcdef"};
  const std::array<std::int32_t, 8> history{
      1000, 1001, 1002, 1003, 1004, 1005, 1006, 1007};
  assert(Window(history, 8, 1008, edge) == "abcdef");
  assert(Window({}, 0, 1001, edge).empty());
  for (auto s : {"\xe0\x9f\xbf", "\xed\xa0\x80", "\xf0\x8f\xbf\xbf",
                 "\xf4\x90\x80\x80"})
    assert(!CompleteEnd(s));
  for (auto s : {"\xe0\xa0\x80", "\xed\x9f\xbf", "\xf0\x90\x80\x80",
                 "\xf4\x8f\xbf\xbf"})
    assert(CompleteEnd(s));
  std::cout << "PASS UTF-8: 8 incomplete positions skipped, 4 complete x 24 "
               "rows, split = whole\n";
  const auto rejects = [&] {
    try {
      const Vocab invalid(tokens, merges, map);
    } catch (const std::invalid_argument&) {
      return true;
    }
    return false;
  };
  merges.emplace_back("no-space");
  assert(rejects());
  merges.pop_back();
  map.pop_back();
  assert(rejects());
  std::cout << "vocab: 17 synthetic byte windows and 2 invalid inputs passed\n";
}

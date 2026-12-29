#include "nemosand/rows.hpp"

#include <cassert>
#include <iostream>

using namespace nemosand;

template<class F>
void Reject(F check) {
  try {
    check();
  } catch (const std::exception&) {
    return;
  }
  throw std::logic_error("invalid input accepted");
}

struct Tokens {
  std::size_t VocabSize() const { return 1100; }
  bool IsSpecial(unsigned id) const { return id == 1099; }
  std::string TokenBytes(unsigned id) const {
    return std::string(1, static_cast<char>('a' + id - 1000));
  }
};

int main() {
  auto cfg = Json::object();
  cfg["version"] = 1;
  cfg["mode"] = "all";
  cfg["engram"] = "/table";
  cfg["vocab"] = "/vocab";
  cfg["adapter_dir"] = "/adapter";
  cfg["alpha"] = 0.8;
  cfg["tau"] = 0.05;
  auto first = ParseSettings(cfg);
  assert(first.At(Region::Thinking, false).alpha == 0.8f);
  auto& phase = cfg["phase"];
  phase["enabled"] = true;
  Reject([&] { ParseSettings(cfg); });
  phase["thinking"]["alpha"] = 0;
  phase["thinking"]["tau"] = 0.1;
  phase["answer"]["alpha"] = 0.7;
  phase["answer"]["tau"] = 0.04;
  const auto s = ParseSettings(cfg);
  assert(s.Key() != first.Key());
  assert(s.At(Region::Thinking, true).alpha == 0);
  assert(s.At(Region::Answer, false).tau == 0.04f);
  assert(s.At(Region::Input, true).alpha == 0.8f);
  phase["enabled"] = false;
  assert(ParseSettings(cfg).Key() == first.Key());
  for (auto bad :
       {Json(-1), Json(true), Json("1"), Json(INFINITY), Json(NAN)}) {
    auto c = cfg;
    c["alpha"] = bad;
    Reject([&] { ParseSettings(c); });
  }
  auto c = cfg;
  c["unknown"] = 0;
  Reject([&] { ParseSettings(c); });
  cfg["mode"] = "prefill";
  assert(ParseSettings(cfg).At(Region::Input, false).alpha == 0);
  cfg["mode"] = "shuffled";
  Reject([&] { ParseSettings(cfg); });
  cfg["shuffle_seed"] = 0;
  assert(ParseSettings(cfg).shuffle_seed == 0);
  const std::array<std::int32_t, 12> ids{4,  1000, 34,   1001, 35,   1002,
                                         34, 1003, 1004, 1005, 1006, 1007};
  Regions regions;
  regions.Extend(ids);
  assert(regions.Before(1) == Region::Answer &&
         regions.Before(3) == Region::Thinking);
  assert(regions.Before(5) == Region::Answer &&
         regions.Before(7) == Region::Thinking);
  regions.Rewind(2);
  regions.Extend(std::array<std::int32_t, 4>{4, 1000, 3, 1001});
  assert(regions.Before(4) == Region::Input);
  regions.Rewind(0);
  auto restored = ids;
  restored[6] = 35;
  regions.Extend(restored);
  assert(regions.Before(12) == Region::Answer);
  Tokens tok;
  for (int tree = 0; tree < 3; ++tree) {
    const auto end = Prefix(8, 3, tree);
    assert((Window(ids, end, 1007, tok) ==
            std::array<std::string, 3>{"defgh", "deh", "defh"}[tree]));
  }
  assert(Window(ids, 7, 1003, tok) == "d");
  assert(Window(ids, 6, 34, tok).empty());
  assert(Window(ids, 6, 1099, tok).empty());
  assert(Window(ids, 5, 1002, tok) == "c");
  assert(Window(std::array<std::int32_t, 8>{1000, 1001, 1002, 1003, 1004, 1005,
                                            1006, 1007},
                8, 1008, tok) == "bcdefghi");
  Reject([&] { Window(ids, 13, 1000, tok); });
  Reject([&] { Window(ids, 1, 1100, tok); });

  // Pinned slot zero. Independent integer oracle, with and without shuffling.
  const Buckets b{
      {76632096046245ULL, 4839876093313ULL, 35959672319349ULL,
       73987337458391ULL},
      {0,         16000057,  32000136,  48000217,  64000314,  80000435,
       96000564,  112000697, 128000880, 144001069, 160001276, 176001487,
       192001740, 208002017, 224002306, 240002613, 256002934, 272003273,
       288003654, 304004047, 320004446, 336004849, 352005258, 368005705},
      {16000057, 16000079, 16000081, 16000097, 16000121, 16000129,
       16000133, 16000183, 16000189, 16000207, 16000211, 16000253,
       16000277, 16000289, 16000307, 16000321, 16000339, 16000381,
       16000393, 16000399, 16000403, 16000409, 16000447, 16000463}};
  b.Validate(768022850);
  const Ids context{77777, 12345, 52639, 999};
  const Rows want{1934045,   29991464,  39473435,  58007375,  76069699,
                  82693516,  111118698, 113040315, 137820306, 157997701,
                  160713069, 180458688, 203337849, 215550275, 228834819,
                  250042926, 265358960, 284408885, 300903676, 319374220,
                  332511232, 337451315, 360485108, 368598057};
  const Rows shuffled{11617829,  17089801,  35909543,  55952528,  78615270,
                      91708590,  101761298, 117890817, 143922865, 158436036,
                      167370692, 180304640, 204031960, 208913076, 227503407,
                      249761364, 271914362, 274186555, 296451097, 319714762,
                      327745273, 340712296, 361768269, 373161295};
  assert(b.Select(context, {}) == want);
  assert(b.Select(context, 23) == shuffled);
  assert(b.Select(Ids{}, {}) == b.offset);
  Reject([&] { b.Validate(384006167); });
  auto broken = b;
  broken.size[4] = 0;
  Reject([&] { broken.Validate(768022850); });

  std::array<std::uint8_t, 3 * kStride> bytes{};
  bytes[1] = 0x38;  // fp16 0.5
  bytes[2] = 0x81;
  bytes[35] = 0x40;  // fp16 2.0
  bytes[36] = 3;
  bytes[kStride + 1] = 0x3c;
  bytes[kStride + 2] = 5;
  bytes[2 * kStride + 1] = 0x7c;
  RowCache cache(bytes, 1);
  assert(cache.Read(0)[0] == -63.5f);
  assert(cache.Read(0)[32] == 6);
  assert(cache.Read(1)[0] == 5);
  assert(cache.Read(0)[32] == 6);
  assert(cache.hits == 1 && cache.misses == 3);
  Reject([&] { cache.Read(2); });
  Reject([&] { cache.Read(3); });
  assert(cache.Read(0)[0] == -63.5f);
  // Partition by slot, not by row. Neighbours include both collisions
  // and cache hits. All 256 positions must retain physical output order.
  constexpr std::size_t total = 256 * 24;
  std::vector<std::uint8_t> data(509 * kStride);
  for (std::size_t i = 0; i < 509; ++i)
    for (std::size_t k = 0; k < 8; ++k) {
      const auto b = i * kStride + k * 34;
      data[b + 1] = 0x3c;
      for (std::size_t j = 2; j < 34; ++j)
        data[b + j] = static_cast<std::uint8_t>(i + k + j);
    }
  RowCache parallel(data, 97), serial(data, 97);
  std::vector<Decoded> actual(total), expected(total);
  std::vector<RowCache::Request> reads;
  unsigned starts = 0;
  parallel.Gather({}, [&] { ++starts; });
  assert(starts == 1);
  for (std::size_t n : {24, 96, 6144, 192, 768, 792, 24}) {
    reads.clear();
    for (std::size_t k = 0; k < n; ++k) {
      const auto id = static_cast<std::uint32_t>(((k / 2) * 97 + k / 37) % 509);
      expected[k] = serial.Read(id);
      reads.push_back({id, actual[k].data()});
    }
    const auto initial = starts;
    parallel.Gather(reads, [&] { ++starts; });
    assert(starts == initial + 1);
    assert(std::memcmp(expected.data(), actual.data(), n * sizeof(Decoded)) ==
           0);
    assert(parallel.hits == serial.hits && parallel.misses == serial.misses);
  }
  // A failed worker must drain its siblings before returning or reusing
  // output buffers. An invalid scale must not be cached.
  Reject([&] {
    parallel.Gather(reads, [] { throw std::runtime_error("launch failed"); });
  });
  parallel.Gather(reads);
  assert(actual.front() == expected.front());
  reads.front().row = 509;
  Reject([&] { parallel.Gather(reads); });
  reads.front().row = 508;
  data[508 * kStride + 1] = 0x7c;
  RowCache bad(data, 97);
  Reject([&] { bad.Gather(reads); });
  data[508 * kStride + 1] = 0x3c;
  bad.Gather(reads);
  assert(actual.front() == serial.Read(508));
  std::cout
      << "PASS parallel gather: collisions, tail widths, errors and recovery\n";

  std::cout << "PASS settings / regions / alternate branches / slot0 24+24 "
               "rows / Q8_0\n";
}

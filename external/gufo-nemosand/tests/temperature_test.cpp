// CPU-only tests of the same cursor and rejection branch the module runs.
#include "nemosand/temperature.hpp"

#include <array>
#include <cassert>
#include <cstdio>
#include <string_view>

namespace {
using gufo::models::nemochonk::sand::TemperatureCursor;
using gufo::models::nemochonk::sand::VerifyDraw;
using Id = TemperatureCursor::Id;

constexpr Id open = 34, close = 35, tool = 9, text = 1024;
TemperatureCursor Make(std::size_t budget = TemperatureCursor::kUnlimited,
                       bool strict = false) {
  return {tool, 0.60F, 0.93F, budget, strict};
}

void Boundaries() {
  auto x = Make();
  // The visible spelling on a normal token must not trigger a switch.
  x.Accept(text, "[THINK]");
  constexpr Id sequence[]{open, text, close, text, open, text, tool, open};
  constexpr float temperatures[]{0.6F, 0.93F, 0.93F, 0.6F,
                                 0.6F, 0.93F, 0.93F, 0.6F};
  for (std::size_t i = 0; i < std::size(sequence); ++i) {
    assert(x.temperature() == temperatures[i]);
    x.Accept(sequence[i], "x");
  }
  assert(!x.thinking);
  auto json = Make(9, true);
  json.Accept(text, "\n ");
  json.Accept(open, "[THINK]");
  assert(json.thinking);
  json.Accept(close, "[/THINK]");
  json.Accept(text, "{\"argument\":\"");
  json.Accept(open, "[THINK]");
  assert(!json.thinking);
  auto direct = Make(9, true);
  direct.Accept(text, "{");
  direct.Accept(open, "[THINK]");
  assert(!direct.thinking);
}

void Budget() {
  auto x = Make(2);
  x.Accept(open, "");
  x.Accept(text, "A");
  x.Accept(close, "");
  x.Accept(open, "");
  assert(x.remaining == 1);
  x.Accept(text, "\xe6");
  assert(x.remaining == 0 && !x.force_close());
  x.Accept(text + 1, "\x97");
  assert(!x.force_close());
  x.Accept(text + 2, "\xa5");
  assert(x.force_close() && x.temperature() == 0.93F);
  x.Accept(close, "");
  assert(!x.force_close() && x.temperature() == 0.60F);
  x.Accept(open, "");
  assert(x.force_close());  // Re-entry never replenishes the budget.
  auto zero = Make(0);
  zero.Accept(open, "");
  assert(zero.force_close());
}

void DraftBranches() {
  auto committed = Make(4);
  committed.Accept(open, "");
  auto proposal = committed;
  proposal.Accept(close, "");
  assert(proposal.temperature() == 0.6F);
  proposal.Accept(text, "A");
  assert(committed.temperature() == 0.93F);
  int corrections = 0;
  auto residual = [&]() -> Id {
    ++corrections;
    return text;
  };
  auto accepted = VerifyDraw(close, 0.65, 0.8, 0.5, residual);
  assert(accepted.accepted && accepted.token == close && corrections == 0);
  auto target = committed;
  target.Accept(accepted.token, "");
  assert(target.temperature() == 0.6F);  // next row including the bonus
  auto rejected = VerifyDraw(close, 0.05, 0.8, 0.5, residual);
  assert(!rejected.accepted && rejected.token == text && corrections == 1);
  assert(committed.thinking && committed.remaining == 4);
  auto pending_close = VerifyDraw(text, 0.0, 1.0, 0.1, [] { return close; });
  assert(!pending_close.accepted && pending_close.token == close);
  assert(committed.thinking);  // correction still pending
  committed.Accept(pending_close.token, "");
  assert(!committed.thinking);
}

void MixedAndRestore() {
  auto greedy = Make(10);
  greedy.answer = greedy.thought = 0;
  for (auto id : {text, open, text, close, text}) {
    assert(greedy.temperature() == 0);
    greedy.Accept(id, "");
  }
  auto a = Make(10);
  auto b = Make(10);
  a.thought = 0.0F;
  b.answer = 0.0F;
  a.Accept(open, "");
  assert(a.temperature() == 0.0F && b.temperature() == 0.0F);
  b.Accept(open, "");
  a.Accept(close, "");
  assert(a.temperature() == 0.60F && b.temperature() == 0.93F);
  constexpr std::array<std::int32_t, 7> prefix{4, 34, 1024, 8, 34, 1024, 1025};
  constexpr std::array<std::int32_t, 7> other{4, 34, 1024, 8, 34, 1024, 35};
  auto bytes = [](auto) { return std::string_view("x"); };
  auto first = Make(3);
  auto second = Make(3);
  first.Restore(prefix, 4, 8, 2, bytes);
  second.Restore(other, 4, 8, 2, bytes);
  assert(first.thinking && first.remaining == 1);
  assert(!second.thinking && second.remaining == 2);
  auto split = Make(3);
  split.Restore(std::span(prefix).first(5), 4, 8, 2, bytes);
  for (const auto id : std::span(prefix).last(2))
    split.Accept(id, bytes(id));
  assert(split.temperature() == first.temperature() &&
         split.remaining == first.remaining);
}
}  // namespace

int main() {
  Boundaries();
  Budget();
  DraftBranches();
  MixedAndRestore();
  std::puts("temperature cursor and verification decisions: PASS");
}

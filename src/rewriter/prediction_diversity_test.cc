#include "rewriter/prediction_diversity.h"

#include <algorithm>
#include <array>
#include <iostream>
#include <numeric>
#include <random>

int main() {
  using namespace mozc::experimental::diversity;
  const Window sample = {{{"こうせい", "構成"},
                          {"こうせいする", "構成する"},
                          {"こうせいした", "構成した"},
                          {"こうせいします", "構成します"},
                          {"こうせい", "公正"},
                          {"こうせい", "校正"},
                          {"こうせい", "コウセイ"},
                          {"こうせいぶん", "構成文"},
                          {"こうせい", "厚生", true},
                          {"こうせい", "更生"}}};
  auto run = [](Window rows, size_t visible) {
    std::array<int, kWindow> ids{};
    std::iota(ids.begin(), ids.end(), 0);
    Diversify(rows, rows.size(), visible, "こうせい", [&](size_t i, size_t j) {
      std::rotate(ids.begin() + j, ids.begin() + i, ids.begin() + i + 1);
    });
    return ids;
  };
  if (run(sample, 5) != std::array<int, kWindow>{0,1,4,5,6,2,3,7,8,9}) return 1;
  if (run(sample, 3) != std::array<int, kWindow>{0,1,4,2,3,5,6,7,8,9}) return 2;
  if (run(sample, 2)[2] != 2) return 3;
  auto blocked = sample;
  blocked[3].fixed = true;
  if (run(blocked, 3)[2] != 2) return 4;
  if (Family(sample[7], "こうせい").surface != "構成文") return 5;
  if (Family({"こうせいする", "別表記"}, "こうせい").surface != "別表記") return 6;
  if (Family({"こうせいする", "構成する"}, "こうせいす").surface != "構成する") return 7;

  std::mt19937 rng(20261225);
  for (int n = 0; n < 10000; ++n) {
    auto rows = sample;
    std::shuffle(rows.begin(), rows.end(), rng);
    const size_t visible = 1 + rng() % 5;
    const auto order = run(rows, visible);
    std::array<bool, kWindow> seen{};
    Window sorted{};
    for (size_t i = 0; i < order.size(); ++i) {
      const auto id = static_cast<size_t>(order[i]);
      if (id >= rows.size() || seen[id]) return 8;
      seen[id] = true;
      if ((i < 2 || rows[i].fixed) && i != id) return 9;
      if (rows[id].reading == "こうせい" && i > id) return 10;
      sorted[i] = rows[id];
    }
    const auto again = run(sorted, visible);
    if (!std::is_sorted(again.begin(), again.end())) return 11;
  }
  std::cout << "Diversity checks and 10000 permutations passed\n";
}

#include "rewriter/name_index.h"
#include <iostream>

int main() {
  using namespace mozc::experimental;
  int checks = 0;
  for (const auto& entry : kNames) {
    for (size_t n = 12; n <= entry.reading.size(); n += 3) {
      ++checks;
      bool found = false;
      for (const auto& match : FindNames(entry.reading.substr(0, n)))
        if (&match == &entry) found = true;
      if (!found) return 1;
    }
  }
  for (const auto bad : {"", "かまど", "まだらめばくな", "かまどみ", "abcd"}) {
    ++checks;
    auto result = FindNames(bad);
    if (result.begin() != result.end()) return 1;
  }
  const auto shared = FindNames("ぜんいんま");
  if (!shared.first || shared.last - shared.first != 2) return 1;
  ++checks;
  std::cout << checks << " checks passed\n";
}

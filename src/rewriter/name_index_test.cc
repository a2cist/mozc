#include "rewriter/name_index.h"
#include <iostream>

int main() {
  using namespace mozc::experimental;
  int checks = 0;
  for (const auto& entry : kNames) {
    for (size_t n = 12; n <= entry.reading.size(); n += 3) {
      ++checks;
      if (FindName(entry.reading.substr(0, n)) != &entry) return 1;
    }
  }
  for (const auto bad : {"", "かまど", "まだらめばくな", "かまどみ", "abcd"}) {
    ++checks;
    if (FindName(bad)) return 1;
  }
  std::cout << checks << " checks passed\n";
}

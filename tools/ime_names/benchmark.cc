// Build against a generated synthetic index, not personal input data.
#include "rewriter/name_index.h"
#include <chrono>
#include <iostream>

int main() {
  using namespace mozc::experimental;
  constexpr size_t rounds = 200000;
  size_t hits = 0;
  const auto start = std::chrono::steady_clock::now();
  for (size_t i = 0; i < rounds; ++i) {
    const auto& e = kNames[(i * 7919) % std::size(kNames)];
    const auto prefix = e.reading.substr(0, 12 + 3 * (i % 4));
    const auto result = FindNames(prefix);
    if (!result.first || &e < result.first || &e >= result.last) return 1;
    hits += result.last - result.first;
  }
  const auto elapsed = std::chrono::steady_clock::now() - start;
  std::cout << std::size(kNames) << " rows, " << rounds << " queries, "
            << hits << " matches, "
            << std::chrono::duration<double, std::micro>(elapsed).count() / rounds
            << " us/query\n";
}

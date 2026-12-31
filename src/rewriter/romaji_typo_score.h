#ifndef MOZC_EXPERIMENTAL_ROMAJI_TYPO_SCORE_H_
#define MOZC_EXPERIMENTAL_ROMAJI_TYPO_SCORE_H_

#include <algorithm>
#include <array>
#include <cstddef>
#include <string_view>

namespace mozc::experimental {

// Compare raw, uncommitted, lower-case QWERTY input with a dictionary
// spelling. No history or input is stored. A shortlist must be supplied
// by the caller. Zero means an exact match, never a correction.
inline constexpr int kReject = 1000;
inline constexpr std::size_t kMaxKeys = 40;

inline bool Adjacent(char a, char b) {
  // Precomputed QWERTY adjacency (quarter-key offsets per row), so the
  // edit-distance inner loop does not rescan the keyboard rows.
  static constexpr bool kAdjacent[26][26] = {
      {false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, true , false, true , false, false, false, true , false, false, true },  // a
      {false, false, false, false, false, false, true , true , false, false, false, false, false, true , false, false, false, false, false, false, false, true , false, false, false, false},  // b
      {false, false, false, true , false, true , false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, true , false, true , false, false},  // c
      {false, false, true , false, true , true , false, false, false, false, false, false, false, false, false, false, false, true , true , false, false, false, false, true , false, false},  // d
      {false, false, false, true , false, false, false, false, false, false, false, false, false, false, false, false, false, true , true , false, false, false, true , false, false, false},  // e
      {false, false, true , true , false, false, true , false, false, false, false, false, false, false, false, false, false, true , false, true , false, true , false, false, false, false},  // f
      {false, true , false, false, false, true , false, true , false, false, false, false, false, false, false, false, false, false, false, true , false, true , false, false, true , false},  // g
      {false, true , false, false, false, false, true , false, false, true , false, false, false, true , false, false, false, false, false, false, true , false, false, false, true , false},  // h
      {false, false, false, false, false, false, false, false, false, true , true , false, false, false, true , false, false, false, false, false, true , false, false, false, false, false},  // i
      {false, false, false, false, false, false, false, true , true , false, true , false, true , true , false, false, false, false, false, false, true , false, false, false, false, false},  // j
      {false, false, false, false, false, false, false, false, true , true , false, true , true , false, true , false, false, false, false, false, false, false, false, false, false, false},  // k
      {false, false, false, false, false, false, false, false, false, false, true , false, false, false, true , true , false, false, false, false, false, false, false, false, false, false},  // l
      {false, false, false, false, false, false, false, false, false, true , true , false, false, true , false, false, false, false, false, false, false, false, false, false, false, false},  // m
      {false, true , false, false, false, false, false, true , false, true , false, false, true , false, false, false, false, false, false, false, false, false, false, false, false, false},  // n
      {false, false, false, false, false, false, false, false, true , false, true , true , false, false, false, true , false, false, false, false, false, false, false, false, false, false},  // o
      {false, false, false, false, false, false, false, false, false, false, false, true , false, false, true , false, false, false, false, false, false, false, false, false, false, false},  // p
      {true , false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, true , false, false, false},  // q
      {false, false, false, true , true , true , false, false, false, false, false, false, false, false, false, false, false, false, false, true , false, false, false, false, false, false},  // r
      {true , false, false, true , true , false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, true , true , false, true },  // s
      {false, false, false, false, false, true , true , false, false, false, false, false, false, false, false, false, false, true , false, false, false, false, false, false, true , false},  // t
      {false, false, false, false, false, false, false, true , true , true , false, false, false, false, false, false, false, false, false, false, false, false, false, false, true , false},  // u
      {false, true , true , false, false, true , true , false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false},  // v
      {true , false, false, false, true , false, false, false, false, false, false, false, false, false, false, false, true , false, true , false, false, false, false, false, false, false},  // w
      {false, false, true , true , false, false, false, false, false, false, false, false, false, false, false, false, false, false, true , false, false, false, false, false, false, true },  // x
      {false, false, false, false, false, false, true , true , false, false, false, false, false, false, false, false, false, false, false, true , true , false, false, false, false, false},  // y
      {true , false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, true , false, false, false, false, true , false, false},  // z
  };
  if (a < 'a' || a > 'z' || b < 'a' || b > 'z') return false;
  return kAdjacent[a - 'a'][b - 'a'];
}

inline int TypoScore(std::string_view input, std::string_view spelling) {
  const auto valid = [](std::string_view s) {
    return !s.empty() && s.size() <= kMaxKeys &&
           s.find_first_not_of("abcdefghijklmnopqrstuvwxyz") ==
               std::string_view::npos;
  };
  if (!valid(input) || !valid(spelling)) return kReject;
  if (input == spelling) return 0;
  if (input.size() < 4 || spelling.size() < 4) return kReject;
  const int budget = std::min(input.size(), spelling.size()) >= 10 ? 6 : 3;
  if (input.size() > spelling.size() + budget / 2 ||
      spelling.size() > input.size() + budget / 2) return kReject;
  // Weighted optimal string alignment. Keep only the last three rows.
  std::array<std::array<int, kMaxKeys + 1>, 3> rows{};
  for (std::size_t j = 0; j <= spelling.size(); ++j)
    rows[0][j] = 3 * static_cast<int>(j);
  for (std::size_t i = 1; i <= input.size(); ++i) {
    auto& row = rows[i % 3];
    const auto& prev = rows[(i - 1) % 3];
    const int erase = i > 1 && input[i - 1] == input[i - 2] ? 2 : 3;
    row[0] = prev[0] + erase;
    for (std::size_t j = 1; j <= spelling.size(); ++j) {
      const char a = input[i - 1], b = spelling[j - 1];
      const int replace = a == b ? 0 : (Adjacent(a, b) ? 2 : kReject);
      row[j] = std::min({prev[j] + erase, row[j - 1] + 3,
                         prev[j - 1] + replace});
      if (i > 1 && j > 1 && a == spelling[j - 2] && input[i - 2] == b) {
        row[j] = std::min(row[j], rows[(i - 2) % 3][j - 2] + 2);
      }
    }
  }
  const int score = rows[input.size() % 3][spelling.size()];
  return score <= budget ? score : kReject;
}
}  // namespace mozc::experimental
#endif  // MOZC_EXPERIMENTAL_ROMAJI_TYPO_SCORE_H_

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
  constexpr std::string_view rows[] = {"qwertyuiop", "asdfghjkl", "zxcvbnm"};
  constexpr int offsets[] = {0, 1, 3};  // quarter-key units
  int x = 0, y = 0, found = 0;
  for (int row = 0; row < 3; ++row) {
    const auto i = rows[row].find(a);
    const auto j = rows[row].find(b);
    if (i != std::string_view::npos) {
      x += static_cast<int>(i) * 4 + offsets[row];
      y += row;
      ++found;
    }
    if (j != std::string_view::npos) {
      x -= static_cast<int>(j) * 4 + offsets[row];
      y -= row;
      ++found;
    }
  }
  return found == 2 && a != b && x >= -4 && x <= 4 && y >= -1 && y <= 1;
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

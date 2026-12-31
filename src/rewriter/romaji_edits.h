#ifndef MOZC_REWRITER_ROMAJI_EDITS_H_
#define MOZC_REWRITER_ROMAJI_EDITS_H_

#include <algorithm>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

#include "rewriter/romaji_typo_score.h"

namespace mozc::experimental {

// Bounded edits on explicit conversion, never on each keystroke.
// Edits are returned in ascending TypoScore order so the caller can
// stop once the score exceeds the best correction found so far.
// Generation order must not decide which edits survive the cap (that
// used to drop adjacent-key replacements near the start of long
// inputs), so all single edits are generated first and the cap is
// applied by score, reserving slots for multi-error repairs.
inline std::vector<std::string> RomajiEdits(std::string_view raw,
                                           bool mixed = false) {
  std::vector<std::string> edits;
  if (raw.size() < 5 || raw.size() > 24 ||
      raw.find_first_not_of("abcdefghijklmnopqrstuvwxyz") !=
          std::string_view::npos) return edits;
  constexpr std::size_t kLimit = 192;
  std::unordered_set<std::string> seen;
  auto add = [&](std::string s) {
    if (s != raw && seen.insert(s).second) edits.push_back(std::move(s));
  };
  for (std::size_t i = 1; i < raw.size(); ++i) {
    std::string s(raw);
    std::swap(s[i - 1], s[i]);
    add(s);
  }
  for (std::size_t i = 0; i < raw.size(); ++i) {
    std::string s(raw);
    s.erase(i, 1);
    add(s);
  }
  constexpr std::string_view vowels = "aiueo";
  auto vowel = [&](char c) { return vowels.find(c) != std::string_view::npos; };
  // A stranded consonant can indicate an omitted vowel. Limit the
  // search to consonant clusters and the final letter.
  for (std::size_t i = 0; i < raw.size() && edits.size() < 64; ++i) {
    if (vowel(raw[i]) || raw[i] == 'n' ||
        (i + 1 < raw.size() && (vowel(raw[i + 1]) || raw[i + 1] == raw[i])))
      continue;
    for (char v : vowels) {
      std::string s(raw);
      s.insert(i + 1, 1, v);
      add(std::move(s));
    }
  }
  // For longer mixed readings, try repairing a misplaced consonant
  // between consonants, then one or two adjacent vowel substitutions.
  if (mixed && raw.size() >= 10) {
    for (std::size_t i = 1; i < raw.size() && edits.size() < 160; ++i) {
      if (vowel(raw[i]) || vowel(raw[i - 1]) ||
          (i + 1 < raw.size() && vowel(raw[i + 1]))) continue;
      for (char v : vowels) {
        if (!Adjacent(raw[i], v)) continue;
        std::string fixed(raw);
        fixed[i] = v;
        for (std::size_t j = 0; j < raw.size() && edits.size() < 160; ++j) {
          if (!vowel(raw[j])) continue;
          for (char a : vowels) {
            if (!Adjacent(raw[j], a)) continue;
            std::string two = fixed;
            two[j] = a;
            add(two);
            for (std::size_t k = j + 1; k < raw.size() && edits.size() < 160; ++k) {
              if (!vowel(raw[k])) continue;
              for (char b : vowels) {
                if (!Adjacent(raw[k], b)) continue;
                std::string three = two;
                three[k] = b;
                add(std::move(three));
              }
            }
          }
        }
      }
    }
  }
  // Adjacent-key replacements at every position; the score-based cap
  // below decides what survives, not the position in the string.
  for (std::size_t i = raw.size(); i > 0; --i) {
    for (char c = 'a'; c <= 'z'; ++c) {
      if (!Adjacent(raw[i - 1], c)) continue;
      std::string s(raw);
      s[i - 1] = c;
      add(s);
    }
  }
  // Score, drop edits the scorer would reject anyway, and apply the
  // cap by score. Multi-error repairs (score >= 4) keep reserved slots
  // so cheap single edits cannot crowd them out.
  std::vector<std::pair<int, std::size_t>> scored;
  for (std::size_t i = 0; i < edits.size(); ++i) {
    const int score = TypoScore(raw, edits[i]);
    if (score < kReject) scored.emplace_back(score, i);
  }
  std::stable_sort(scored.begin(), scored.end(),
                   [](const auto& a, const auto& b) {
                     return a.first < b.first;
                   });
  constexpr std::size_t kMultiReserve = 32;
  std::vector<bool> selected(scored.size(), false);
  std::size_t taken = 0;
  for (std::size_t i = 0; i < scored.size() && taken < kMultiReserve; ++i) {
    if (scored[i].first >= 4) {
      selected[i] = true;
      ++taken;
    }
  }
  for (std::size_t i = 0; i < scored.size() && taken < kLimit; ++i) {
    if (!selected[i] && scored[i].first < 4) {
      selected[i] = true;
      ++taken;
    }
  }
  for (std::size_t i = 0; i < scored.size() && taken < kLimit; ++i) {
    if (!selected[i]) {
      selected[i] = true;
      ++taken;
    }
  }
  std::vector<std::string> result;
  result.reserve(taken);
  for (std::size_t i = 0; i < scored.size(); ++i) {
    if (selected[i]) result.push_back(std::move(edits[scored[i].second]));
  }
  return result;
}

}  // namespace mozc::experimental
#endif  // MOZC_REWRITER_ROMAJI_EDITS_H_

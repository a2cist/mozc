#ifndef MOZC_REWRITER_ROMAJI_EDITS_H_
#define MOZC_REWRITER_ROMAJI_EDITS_H_

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "rewriter/romaji_typo_score.h"

namespace mozc::experimental {

// Bounded edits on explicit conversion, never on each keystroke.
inline std::vector<std::string> RomajiEdits(std::string_view raw,
                                           bool mixed = false) {
  std::vector<std::string> edits;
  if (raw.size() < 5 || raw.size() > 24 ||
      raw.find_first_not_of("abcdefghijklmnopqrstuvwxyz") !=
          std::string_view::npos) return edits;
  constexpr std::size_t kLimit = 128;
  auto add = [&](std::string s) {
    if (edits.size() < kLimit && s != raw &&
        std::find(edits.begin(), edits.end(), s) == edits.end())
      edits.push_back(std::move(s));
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
  // Keep at least 32 slots for ordinary single-key replacements.
  if (mixed && raw.size() >= 10) {
    for (std::size_t i = 1; i < raw.size() && edits.size() < 96; ++i) {
      if (vowel(raw[i]) || vowel(raw[i - 1]) ||
          (i + 1 < raw.size() && vowel(raw[i + 1]))) continue;
      for (char v : vowels) {
        if (!Adjacent(raw[i], v)) continue;
        std::string fixed(raw);
        fixed[i] = v;
        for (std::size_t j = 0; j < raw.size() && edits.size() < 96; ++j) {
          if (!vowel(raw[j])) continue;
          for (char a : vowels) {
            if (!Adjacent(raw[j], a)) continue;
            std::string two = fixed;
            two[j] = a;
            add(two);
            for (std::size_t k = j + 1; k < raw.size() && edits.size() < 96; ++k) {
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
  // Prioritize errors near the cursor for longer strings.
  for (std::size_t i = raw.size(); i > 0 && edits.size() < kLimit; --i) {
    for (char c = 'a'; c <= 'z'; ++c) {
      if (!Adjacent(raw[i - 1], c)) continue;
      std::string s(raw);
      s[i - 1] = c;
      add(s);
    }
  }
  return edits;
}

}  // namespace mozc::experimental
#endif  // MOZC_REWRITER_ROMAJI_EDITS_H_

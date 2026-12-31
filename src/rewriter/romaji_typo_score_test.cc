#include "rewriter/romaji_typo_score.h"
#include "rewriter/romaji_edits.h"

#include <algorithm>
#include <iostream>
#include <set>
#include <string>
#include <string_view>

int main() {
  using mozc::experimental::kReject;
  using mozc::experimental::TypoScore;
  struct Case { std::string_view input, target; int expected; };
  constexpr Case cases[] = {
      {"uchimachigai", "uchimachigai", 0},
      {"uchiamchigai", "uchimachigai", 2},
      {"uti amtigai", "utimatigai", kReject},
      {"utiamtigai", "utimatigai", 2},
      {"utomstigao", "utimatigai", 6},
      {"uchimachigao", "uchimachigai", 2},
      {"uchimachigaii", "uchimachigai", 2},
      {"uchimachigai", "uchimachigaii", 3},
      {"uchimachigaxi", "uchimachigai", 3},
      {"kya", "kyo", kReject},
      {"kana", "kano", kReject},
      {"test1", "tests", kReject},
      {"GoogleIME", "googleime", kReject},
      {"", "kana", kReject},
      {"abcdefghijklmnopqrstuvwxyzabcdefghijklmno", "kana", kReject},
      {"manga", "mang", 3},
      {"qwerty", "asdfgh", kReject},
  };
  int errors = 0;
  for (const auto& c : cases) {
    const int result = TypoScore(c.input, c.target);
    if (result != c.expected) {
      std::cerr << c.input << " expected " << c.expected << " got " << result << '\n';
      ++errors;
    }
  }

  using mozc::experimental::RomajiEdits;
  for (const auto raw : {"uchiamchigai", "uchimachigao", "uchimachigaii"}) {
    const auto edits = RomajiEdits(raw);
    if (std::find(edits.begin(), edits.end(), "uchimachigai") == edits.end())
      ++errors;
  }
  if (!RomajiEdits("ab").empty() || !RomajiEdits("123456").empty() ||
      RomajiEdits("abcdefghijklmnoqrstuvwxy").size() > 192) ++errors;
  const auto contains = [](std::string_view raw, std::string_view expected,
                           bool mixed) {
    auto edits = RomajiEdits(raw, mixed);
    return std::find(edits.begin(), edits.end(), expected) != edits.end();
  };
  if (!contains("utomstigao", "utimatigai", true) ||
      !contains("utomstigai", "utimatigai", true) ||
      contains("utomstigao", "utimatigai", false) ||
      !contains("utimtigai", "utimatigai", true) ||
      !contains("kakikomikstao", "kakikomikatai", true) ||
      RomajiEdits("ssssssssssssssssssssssss", true).size() > 192) {
    ++errors;
  }
  // Adjacent-key replacement near the start of a long input must
  // survive the cap (generation order used to drop it), and edits are
  // returned in ascending score order for early exit in the caller.
  if (!contains("ahinkansennoyakusoku", "shinkansennoyakusoku", true))
    ++errors;
  {
    const auto edits = RomajiEdits("utomstigao", true);
    int previous = 0;
    for (const auto& edit : edits) {
      const int score = TypoScore("utomstigao", edit);
      if (score < previous || score >= kReject) ++errors;
      previous = score;
    }
  }
  // Single-error recall at the spelling stage. Freeze the case counts so
  // accidentally dropping keyboard neighbors cannot silently shrink the test.
  int counts[3] = {};
  for (const std::string base : {"uchimachigai", "utimatigai", "jiyuuka",
                                 "katakana", "shinkansen", "mahoujin"}) {
    std::set<std::string> variants[3];
    for (size_t i = 0; i < base.size(); ++i) {
      if (i > 0 && base[i] != base[i - 1]) {
        auto raw = base;
        std::swap(raw[i], raw[i - 1]);
        variants[0].insert(raw);
      }
      for (char c = 'a'; c <= 'z'; ++c) {
        if (!mozc::experimental::Adjacent(base[i], c)) continue;
        auto raw = base;
        raw[i] = c;
        variants[1].insert(raw);
      }
      auto raw = base;
      raw.insert(i, 1, base[i]);
      variants[2].insert(raw);
    }
    for (int kind = 0; kind < 3; ++kind) {
      for (const auto& raw : variants[kind]) {
        ++counts[kind];
        if (!contains(raw, base, true) || TypoScore(raw, base) >= kReject) {
          std::cerr << "Missed " << raw << " -> " << base << '\n';
          ++errors;
        }
      }
    }
  }
  if (counts[0] != 48 || counts[1] != 241 || counts[2] != 54) ++errors;
  std::cout << "Score and edit generator failures: " << errors << '\n';
  return errors != 0;
}

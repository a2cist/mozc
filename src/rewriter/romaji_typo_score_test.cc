#include "rewriter/romaji_typo_score.h"
#include "rewriter/romaji_edits.h"

#include <iostream>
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
      RomajiEdits("abcdefghijklmnoqrstuvwxy").size() > 128) ++errors;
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
      RomajiEdits("ssssssssssssssssssssssss", true).size() > 128) {
    ++errors;
  }
  std::cout << "Score and edit generator failures: " << errors << '\n';
  return errors != 0;
}

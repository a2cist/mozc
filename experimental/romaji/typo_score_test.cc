#include "typo_score.h"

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
  std::cout << sizeof(cases) / sizeof(Case) << " cases, " << errors << " failures\n";
  return errors != 0;
}

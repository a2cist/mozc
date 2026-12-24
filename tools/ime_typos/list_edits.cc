// Standalone input for the dictionary regression check.
#include <iostream>
#include <string>
#include <string_view>

#include "rewriter/romaji_edits.h"
#include "rewriter/romaji_typo_score.h"

int main() {
  for (const char* raw : {"uchiamchigai", "utiamtigai", "utomstigao",
                          "uchimachigao", "uchimachigaii", "utimtigai"}) {
    const std::string_view keys(raw);
    const bool mixed = keys != "uchimachigao" && keys != "uchimachigaii";
    for (const auto& edit : mozc::experimental::RomajiEdits(raw, mixed)) {
      std::cout << raw << '\t' << edit << '\t'
                << mozc::experimental::TypoScore(raw, edit) << '\n';
    }
  }
}

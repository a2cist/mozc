#ifndef MOZC_REWRITER_ROMAJI_EDITS_H_
#define MOZC_REWRITER_ROMAJI_EDITS_H_

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "rewriter/romaji_typo_score.h"

namespace mozc::experimental {

// Single edits only. The bound is per explicit conversion, not per keydown.
inline std::vector<std::string> RomajiEdits(std::string_view raw) {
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

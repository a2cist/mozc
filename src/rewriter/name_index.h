#ifndef MOZC_REWRITER_NAME_INDEX_H_
#define MOZC_REWRITER_NAME_INDEX_H_

#include <algorithm>
#include <array>
#include <string_view>

namespace mozc::experimental {
struct NameEntry {
  std::string_view reading;
  std::string_view value;
};

// Hand-curated smoke-test lexicon, ordered by UTF-8 reading.
// Character references: https://kimetsu.com/anime/character/yukakuhen/
// The final entry is the requested prefix regression case.
inline constexpr std::array<NameEntry, 5> kNames{{
    {"あがつまぜんいつ", "我妻善逸"},
    {"かまどたんじろう", "竈門炭治郎"},
    {"かまどねずこ", "竈門禰豆子"},
    {"はしびらいのすけ", "嘴平伊之助"},
    {"まだらめばく", "斑目貘"},
}};

// Require at least four hiragana characters. This index contains only
// three-byte hiragana readings. Reject partial UTF-8 sequences.
inline const NameEntry* FindName(std::string_view prefix) {
  if (prefix.size() < 12 || prefix.size() % 3 != 0) return nullptr;
  auto it = std::lower_bound(kNames.begin(), kNames.end(), prefix,
      [](const NameEntry& e, std::string_view p) { return e.reading < p; });
  if (it == kNames.end() || it->reading.substr(0, prefix.size()) != prefix)
    return nullptr;
  return &*it;
}
}  // namespace mozc::experimental
#endif

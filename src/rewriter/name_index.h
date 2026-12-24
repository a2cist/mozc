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
// https://jujutsukaisen.jp/character/ (kana readings manually normalized)
inline constexpr std::array<NameEntry, 20> kNames{{
    {"あがつまぜんいつ", "我妻善逸"},
    {"いたどりゆうじ", "虎杖悠仁"},
    {"おっこつゆうた", "乙骨憂太"},
    {"かしもはじめ", "鹿紫雲一"},
    {"かまどたんじろう", "竈門炭治郎"},
    {"かまどねずこ", "竈門禰豆子"},
    {"ぜんいんおうぎ", "禪院扇"},
    {"ぜんいんなおや", "禪院直哉"},
    {"ぜんいんまい", "禪院真依"},
    {"ぜんいんまき", "禪院真希"},
    {"たかばふみひこ", "髙羽史彦"},
    {"ちょうそう", "脹相"},
    {"つくもゆき", "九十九由基"},
    {"はかりきんじ", "秤金次"},
    {"はしびらいのすけ", "嘴平伊之助"},
    {"ひぐるまひろみ", "日車寛見"},
    {"ふしぐろめぐみ", "伏黒恵"},
    {"ほしきらら", "星綺羅羅"},
    {"まだらめばく", "斑目貘"},
    {"やがまさみち", "夜蛾正道"},
}};

// Require at least four hiragana characters. This index contains only
// three-byte hiragana readings. Reject partial UTF-8 sequences.
struct Matches {
  const NameEntry* first;
  const NameEntry* last;
  const NameEntry* begin() const { return first; }
  const NameEntry* end() const { return last; }
};

inline Matches FindNames(std::string_view prefix) {
  if (prefix.size() < 12 || prefix.size() % 3 != 0) return {};
  auto it = std::lower_bound(kNames.begin(), kNames.end(), prefix,
      [](const NameEntry& e, std::string_view p) { return e.reading < p; });
  const auto first = it;
  while (it != kNames.end() && it->reading.substr(0, prefix.size()) == prefix)
    ++it;
  return {kNames.data() + (first - kNames.begin()),
          kNames.data() + (it - kNames.begin())};
}
}  // namespace mozc::experimental
#endif

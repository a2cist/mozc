#ifndef MOZC_REWRITER_NAME_INDEX_H_
#define MOZC_REWRITER_NAME_INDEX_H_

#include <algorithm>
#include <iterator>
#include <string_view>

namespace mozc::experimental {
struct NameEntry {
  std::string_view reading;
  std::string_view value;
};

inline constexpr NameEntry kNames[] = {
#include "rewriter/name_entries.inc"
};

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
  auto it = std::lower_bound(std::begin(kNames), std::end(kNames), prefix,
      [](const NameEntry& e, std::string_view p) { return e.reading < p; });
  const auto end = std::upper_bound(it, std::end(kNames), prefix,
      [](std::string_view p, const NameEntry& entry) {
        return p < entry.reading.substr(0, p.size());
      });
  return {it, end};
}
}  // namespace mozc::experimental
#endif

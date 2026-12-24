#ifndef MOZC_REWRITER_PREDICTION_DIVERSITY_H_
#define MOZC_REWRITER_PREDICTION_DIVERSITY_H_

#include <algorithm>
#include <array>
#include <cstddef>
#include <string_view>

namespace mozc::experimental::diversity {
struct Entry {
  std::string_view reading;
  std::string_view surface;
  bool fixed = false;
};

// Only strip a complete grammatical ending shared by both the reading and
// surface. A shared prefix alone does not make two compounds equivalent.
inline Entry Family(Entry e, std::string_view input) {
  if (e.fixed || e.reading.empty() || e.surface.empty() ||
      e.reading.substr(0, input.size()) != input) return {{}, {}, true};
  constexpr std::string_view endings[] = {
      "していました", "しています", "しません", "しました", "している",
      "されている", "される", "します", "しない", "したい", "する",
      "した", "して", "でした", "です", "だった", "だと", "では",
      "には", "から", "まで", "なら", "は", "が", "を", "に", "の", "で"};
  for (const auto ending : endings) {
    if (e.reading.size() < input.size() + ending.size() ||
        e.surface.size() <= ending.size()) continue;
    if (e.reading.substr(e.reading.size() - ending.size()) == ending &&
        e.surface.substr(e.surface.size() - ending.size()) == ending) {
      e.reading.remove_suffix(ending.size());
      e.surface.remove_suffix(ending.size());
      break;
    }
  }
  return e;
}

inline constexpr size_t kWindow = 10;
using Window = std::array<Entry, kWindow>;

// Return indices for a stable promotion, or the original index. The caller
// applies each move to both the window and the actual candidate list.
inline size_t Replacement(const Window& rows, const Window& families,
                          size_t count, size_t pos,
                          std::string_view input) {
  if (pos < 2 || pos >= count || count > kWindow ||
      rows[pos].reading == input || rows[pos].fixed) return pos;
  auto occurrences = [&](const Entry& family) {
    if (family.fixed) return -1;
    int total = 0;
    for (size_t i = 0; i < pos; ++i) {
      const auto& earlier = families[i];
      if (!earlier.fixed && earlier.reading == family.reading &&
          earlier.surface == family.surface) ++total;
    }
    return total;
  };
  if (occurrences(families[pos]) < 2) return pos;
  for (size_t i = pos + 1; i < count; ++i) {
    const int seen = occurrences(families[i]);
    if (seen < 0) break;
    if (seen == 0) return i;
    // Never push down a complete reading or a different family.
    if (rows[i].reading == input || seen < 2) break;
  }
  return pos;
}

template <typename Move>
bool Diversify(Window rows, size_t count, size_t visible,
               std::string_view input, Move move) {
  if (input.empty() || count > kWindow) return false;
  bool changed = false;
  const auto limit = std::min<size_t>({count, visible, 5});
  if (limit < 3 || count < 4) return false;
  Window families{};
  for (size_t i = 0; i < count; ++i) families[i] = Family(rows[i], input);
  for (size_t pos = 2; pos < limit; ++pos) {
    const size_t pick = Replacement(rows, families, count, pos, input);
    if (pick == pos) continue;
    std::rotate(rows.begin() + pos, rows.begin() + pick, rows.begin() + pick + 1);
    std::rotate(families.begin() + pos, families.begin() + pick,
                families.begin() + pick + 1);
    move(pick, pos);
    changed = true;
  }
  return changed;
}
}  // namespace mozc::experimental::diversity
#endif

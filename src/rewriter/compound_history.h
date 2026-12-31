#ifndef MOZC_REWRITER_COMPOUND_HISTORY_H_
#define MOZC_REWRITER_COMPOUND_HISTORY_H_

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace mozc::experimental {

// How to place a learned pair next to candidates that already exist.
// Only a variant that is already present is treated as a duplicate; its
// partner is still inserted, adjacent to the existing one. When both
// variants already exist but are separated, the later one is moved next
// to the earlier one instead of inserting copies.
struct PairInsertionPlan {
  // Pair indices (0 and/or 1) that are missing and must be inserted, in
  // order, starting at insert_at.
  std::vector<int> missing;
  int insert_at = 0;
  // When both variants exist but are not adjacent: move the candidate at
  // move_from to move_to. -1 when no move is needed.
  int move_from = -1;
  int move_to = -1;
};

template <typename T>
struct PairValueIdentity {
  using type = T;
};

template <typename T>
PairInsertionPlan PlanPairInsertion(
    const std::vector<T>& existing,
    const typename PairValueIdentity<T>::type& first,
    const typename PairValueIdentity<T>::type& second) {
  int index[2] = {-1, -1};
  for (int i = 0; i < static_cast<int>(existing.size()); ++i) {
    if (index[0] < 0 && existing[i] == first) index[0] = i;
    if (index[1] < 0 && existing[i] == second) index[1] = i;
  }
  PairInsertionPlan plan;
  if (index[0] >= 0 && index[1] >= 0) {
    const int earlier = std::min(index[0], index[1]);
    const int later = std::max(index[0], index[1]);
    if (later > earlier + 1) {
      plan.move_from = later;
      plan.move_to = earlier + 1;
    }
    return plan;
  }
  if (index[0] >= 0 || index[1] >= 0) {
    const int present = index[0] >= 0 ? 0 : 1;
    plan.missing = {1 - present};
    plan.insert_at = index[present] + 1;
    return plan;
  }
  plan.missing = {0, 1};
  // Keep the converter's top candidate first.
  plan.insert_at = existing.empty() ? 0 : 1;
  return plan;
}

// Session-local policy. The caller supplies normalized, confirmed segment
// boundaries, never inferred splits or uncommitted preedit text. A joined
// (single-segment) commit is only matched against boundaries that were
// already observed, or against a boundary the caller validated with the
// dictionary; see CommitJoined.
class CompoundHistory {
 public:
  struct Boundary {
    std::u32string stem_reading;
    std::u32string stem;
    std::u32string ending_reading;

    bool operator<(const Boundary& rhs) const {
      return std::tie(stem_reading, stem, ending_reading) <
             std::tie(rhs.stem_reading, rhs.stem, rhs.ending_reading);
    }
    bool operator==(const Boundary& rhs) const {
      return stem_reading == rhs.stem_reading && stem == rhs.stem &&
             ending_reading == rhs.ending_reading;
    }
  };

  enum class Mode { kDisabled, kReadOnly, kLearn };
  explicit CompoundHistory(std::size_t limit = 4096) : limit_(limit) {}

  // One call per commit, including rejected ones. Only the most recent
  // commit is reversible. Store at most two distinct observed endings.
  bool Commit(const Boundary& key, std::u32string_view ending,
              std::uint64_t id, Mode mode, bool exactly_two_segments) {
    undo_.reset();
    if (mode != Mode::kLearn || !exactly_two_segments || id == 0 ||
        !Valid(key) || ending.empty() || ending.size() > 2 ||
        (!Kanji(ending) && ending != key.ending_reading)) {
      return false;
    }
    auto it = groups_.find(key);
    std::optional<std::pair<Boundary, std::vector<Variant>>> evicted;
    if (it == groups_.end() && groups_.size() >= limit_) {
      // A full store must not block every new pair forever: evict a
      // singleton with the fewest observations; preserve every formed
      // pair. The tie break is deterministic (map order).
      auto victim = groups_.end();
      for (auto candidate = groups_.begin(); candidate != groups_.end();
           ++candidate) {
        if (candidate->second.size() == 1 &&
            (victim == groups_.end() ||
             candidate->second.front().count < victim->second.front().count)) {
          victim = candidate;
        }
      }
      if (victim == groups_.end()) return false;
      evicted = *victim;
      groups_.erase(victim);
    }
    auto& variants = groups_[key];
    auto found = std::find_if(variants.begin(), variants.end(),
                              [ending](const Variant& v) {
                                return v.text == ending;
                              });
    if (found == variants.end() && variants.size() == 2) {
      if (evicted) groups_.insert(*evicted);
      return false;
    }
    undo_ = UndoRecord{id, key, variants, evicted};
    if (found == variants.end()) {
      variants.push_back({std::u32string(ending), 1});
    } else if (found->count < 1000000) {
      ++found->count;
    }
    if (variants.size() == 2 && variants[1].count > variants[0].count) {
      std::swap(variants[0], variants[1]);
    }
    return true;
  }

  // Learn from a joined (single-segment) commit such as 自由化, which the
  // converter often produces as one segment instead of 自由+化. The split
  // is never guessed here: the commit only counts when its stem and
  // reading match a boundary that was already observed, so confirming
  // 自由か as two segments and then 自由化 as one segment completes the
  // pair, and repeating the joined form updates its frequency. Returns
  // false (without learning) when no stored boundary matches or the
  // match is ambiguous; the caller may then try a dictionary-validated
  // boundary and call Commit directly.
  bool CommitJoined(std::u32string_view reading, std::u32string_view value,
                    std::uint64_t id, Mode mode,
                    bool* observed_boundary = nullptr,
                    bool existing_variant_only = false) {
    undo_.reset();
    if (observed_boundary) *observed_boundary = false;
    if (mode != Mode::kLearn || id == 0 || groups_.empty() ||
        reading.size() > 16 || value.size() < 3 || value.size() > 18 ||
        !Reading(reading)) {
      return false;
    }
    std::optional<std::pair<Boundary, std::u32string>> match;
    for (std::size_t ending_size = 1; ending_size <= 2; ++ending_size) {
      if (value.size() <= ending_size + 1) continue;
      const auto stem = value.substr(0, value.size() - ending_size);
      const auto ending = value.substr(stem.size());
      if (!Kanji(stem)) continue;
      for (std::size_t i = 1; i < reading.size(); ++i) {
        const auto it = groups_.find({std::u32string(reading.substr(0, i)),
                                      std::u32string(stem),
                                      std::u32string(reading.substr(i))});
        if (it == groups_.end()) continue;
        const auto& key = it->first;
        if (!Kanji(ending) && ending != key.ending_reading) continue;
        if (observed_boundary) *observed_boundary = true;
        if (match && !(match->first == key)) return false;  // Ambiguous.
        match = {key, std::u32string(ending)};
      }
    }
    if (!match) return false;
    // A synthetic NO_LEARNING candidate can confirm an already active
    // pair, never introduce or resurrect an unobserved variant.
    if (existing_variant_only) {
      const auto& variants = groups_.find(match->first)->second;
      if (variants.size() != 2 ||
          std::none_of(variants.begin(), variants.end(), [&](const Variant& v) {
            return v.text == match->second;
          })) {
        return false;
      }
    }
    return Commit(match->first, match->second, id, mode, true);
  }

  // Validators for callers that derive a boundary from the dictionary.
  static bool IsKanjiText(std::u32string_view s) {
    return !s.empty() && Kanji(s);
  }
  static bool IsReadingText(std::u32string_view s) { return Reading(s); }
  static std::optional<Boundary> MakeBoundary(std::u32string stem_reading,
                                              std::u32string stem,
                                              std::u32string ending_reading) {
    Boundary key{std::move(stem_reading), std::move(stem),
                 std::move(ending_reading)};
    if (!Valid(key)) return std::nullopt;
    return key;
  }

  std::vector<std::u32string> Lookup(const Boundary& key, Mode mode) const {
    if (mode == Mode::kDisabled || !Valid(key)) return {};
    const auto it = groups_.find(key);
    if (it == groups_.end() || it->second.size() != 2) return {};
    return {key.stem + it->second[0].text, key.stem + it->second[1].text};
  }

  // The converter may join previously observed segments. Probe only exact
  // stored boundaries (at most 2 * 15 lookups), without learning a new split.
  std::u32string Alternate(const std::u32string& reading,
                           const std::u32string& top, Mode mode,
                           Boundary* matched = nullptr) const {
    if (mode == Mode::kDisabled || groups_.empty() || reading.size() < 2 ||
        reading.size() > 16 || top.size() < 3 || top.size() > 18 ||
        !Reading(reading)) return {};
    std::u32string answer;
    const Boundary* boundary = nullptr;
    for (std::size_t n = 1; n <= 2 && n + 2 <= top.size(); ++n) {
      const auto stem = top.substr(0, top.size() - n);
      if (!Kanji(stem)) continue;
      const auto suffix = top.substr(stem.size());
      for (std::size_t i = 1; i < reading.size(); ++i) {
        const auto it = groups_.find({reading.substr(0, i), stem,
                                      reading.substr(i)});
        if (it == groups_.end() || it->second.size() != 2) continue;
        const auto& pair = it->second;
        for (int j = 0; j < 2; ++j) {
          if (pair[j].text != suffix) continue;
          const auto other = stem + pair[1 - j].text;
          // Even equal outputs can have different suffix readings.
          if (boundary != nullptr) return {};
          boundary = &it->first;
          answer = other;
        }
      }
    }
    if (matched && boundary) *matched = *boundary;
    return answer;
  }

  // A commit that this history did not learn from still ends the window
  // in which the previous commit can be undone.
  void InvalidateUndo() { undo_.reset(); }

  // Forget one observed surface form (e.g. the user deleted the candidate
  // from history). Removing one side deactivates the pair; the other side
  // stays recorded but is never offered alone.
  bool EraseVariant(std::u32string_view reading, std::u32string_view value) {
    bool erased = false;
    for (auto it = groups_.begin(); it != groups_.end();) {
      const Boundary& key = it->first;
      if (key.stem_reading + key.ending_reading != reading ||
          value.substr(0, key.stem.size()) != key.stem) {
        ++it;
        continue;
      }
      const std::u32string_view ending = value.substr(key.stem.size());
      auto& variants = it->second;
      const auto found = std::find_if(
          variants.begin(), variants.end(),
          [ending](const Variant& v) { return v.text == ending; });
      if (found == variants.end()) {
        ++it;
        continue;
      }
      variants.erase(found);
      erased = true;
      if (variants.empty()) {
        it = groups_.erase(it);
      } else {
        ++it;
      }
    }
    if (erased) undo_.reset();
    return erased;
  }

  bool Revert(std::uint64_t id) {
    if (!undo_ || undo_->id != id) return false;
    if (undo_->previous.empty()) {
      groups_.erase(undo_->key);
    } else {
      groups_[undo_->key] = std::move(undo_->previous);
    }
    if (undo_->evicted) groups_.insert(std::move(*undo_->evicted));
    undo_.reset();
    return true;
  }

  // Versioned, little-endian snapshot. Never serialize undo or raw key events.
  std::string Serialize() const {
    std::string bytes = "MCH1";
    auto number = [&](std::uint32_t n) {
      for (int i = 0; i < 4; ++i) {
        bytes.push_back(static_cast<char>(n & 255));
        n >>= 8;
      }
    };
    auto field = [&](const std::u32string& s) {
      number(s.size());
      for (char32_t c : s) number(c);
    };
    number(groups_.size());
    for (const auto& [key, variants] : groups_) {
      field(key.stem_reading);
      field(key.stem);
      field(key.ending_reading);
      number(variants.size());
      for (const auto& v : variants) {
        field(v.text);
        number(v.count);
      }
    }
    return bytes;
  }

  bool Restore(std::string_view bytes) {
    if (bytes.substr(0, 4) != "MCH1") return false;
    bytes.remove_prefix(4);
    auto number = [&]() -> std::uint32_t {
      if (bytes.size() < 4) return 0xffffffffu;
      std::uint32_t n = 0;
      for (int i = 0; i < 4; ++i)
        n |= static_cast<std::uint32_t>(
                 static_cast<unsigned char>(bytes[i])) << (8 * i);
      bytes.remove_prefix(4);
      return n;
    };
    auto field = [&](std::u32string& s) {
      const auto length = number();
      if (length == 0 || length > 16 || bytes.size() < 4 * length) return false;
      for (std::uint32_t i = 0; i < length; ++i) s.push_back(number());
      return true;
    };
    const auto count = number();
    if (count > limit_) return false;
    decltype(groups_) restored;
    for (std::uint32_t i = 0; i < count; ++i) {
      Boundary key;
      if (!field(key.stem_reading) || !field(key.stem) ||
          !field(key.ending_reading) || !Valid(key)) return false;
      const auto size = number();
      if (size < 1 || size > 2) return false;
      auto& variants = restored[key];
      if (!variants.empty()) return false;
      for (std::uint32_t j = 0; j < size; ++j) {
        std::u32string text;
        if (!field(text) || text.size() > 2 ||
            (!Kanji(text) && text != key.ending_reading)) return false;
        const auto n = number();
        if (n == 0 || n > 1000000 ||
            (j && (variants.front().text == text ||
                   n > static_cast<std::uint32_t>(variants.front().count))))
          return false;
        variants.push_back({std::move(text), static_cast<int>(n)});
      }
    }
    if (!bytes.empty()) return false;
    groups_.swap(restored);
    undo_.reset();
    return true;
  }

  void Clear() {
    groups_.clear();
    undo_.reset();
  }

 private:
  static bool Kanji(std::u32string_view s) {
    return std::all_of(s.begin(), s.end(), [](char32_t c) {
      return (c >= 0x4e00 && c <= 0x9fff) || (c >= 0x3400 && c <= 0x4dbf);
    });
  }
  static bool Reading(std::u32string_view s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](char32_t c) {
      return c >= 0x3041 && c <= 0x3096;
    });
  }
  static bool Valid(const Boundary& key) {
    return key.stem.size() >= 2 && key.stem.size() <= 16 &&
           key.stem_reading.size() <= 16 && key.ending_reading.size() <= 16 &&
           key.stem_reading.size() + key.ending_reading.size() <= 16 &&
           Kanji(key.stem) && Reading(key.stem_reading) &&
           Reading(key.ending_reading);
  }
  struct Variant {
    std::u32string text;
    int count;
  };
  struct UndoRecord {
    std::uint64_t id;
    Boundary key;
    std::vector<Variant> previous;
    // A singleton group evicted to make room for this commit, if any.
    std::optional<std::pair<Boundary, std::vector<Variant>>> evicted;
  };
  std::size_t limit_;
  std::map<Boundary, std::vector<Variant>> groups_;
  std::optional<UndoRecord> undo_;
};

}  // namespace mozc::experimental
#endif  // MOZC_REWRITER_COMPOUND_HISTORY_H_

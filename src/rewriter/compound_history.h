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

// Session-local policy. The caller supplies normalized, confirmed segment
// boundaries, never inferred splits or uncommitted preedit text.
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
    if (it == groups_.end() && groups_.size() >= limit_) return false;
    auto& variants = groups_[key];
    auto found = std::find_if(variants.begin(), variants.end(),
                              [ending](const Variant& v) {
                                return v.text == ending;
                              });
    if (found == variants.end() && variants.size() == 2) return false;
    undo_ = UndoRecord{id, key, variants};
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

  std::vector<std::u32string> Lookup(const Boundary& key, Mode mode) const {
    if (mode == Mode::kDisabled || !Valid(key)) return {};
    const auto it = groups_.find(key);
    if (it == groups_.end() || it->second.size() != 2) return {};
    return {key.stem + it->second[0].text, key.stem + it->second[1].text};
  }

  bool Revert(std::uint64_t id) {
    if (!undo_ || undo_->id != id) return false;
    if (undo_->previous.empty()) {
      groups_.erase(undo_->key);
    } else {
      groups_[undo_->key] = std::move(undo_->previous);
    }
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
  };
  std::size_t limit_;
  std::map<Boundary, std::vector<Variant>> groups_;
  std::optional<UndoRecord> undo_;
};

}  // namespace mozc::experimental
#endif  // MOZC_REWRITER_COMPOUND_HISTORY_H_

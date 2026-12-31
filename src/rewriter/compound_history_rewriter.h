#ifndef MOZC_REWRITER_COMPOUND_HISTORY_REWRITER_H_
#define MOZC_REWRITER_COMPOUND_HISTORY_REWRITER_H_

#include <algorithm>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "base/file_util.h"
#include "storage/encrypted_string_storage.h"

#include "base/strings/unicode.h"
#include "converter/attribute.h"
#include "converter/candidate.h"
#include "converter/segments.h"
#include "dictionary/dictionary_interface.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "request/conversion_request.h"
#include "rewriter/compound_history.h"
#include "rewriter/rewriter_interface.h"

namespace mozc::experimental {

class CompoundHistoryRewriter final : public RewriterInterface {
 public:
  // Tests may omit the filename to keep the rewriter in memory.
  explicit CompoundHistoryRewriter(std::string filename = {})
      : filename_(std::move(filename)), loaded_(filename_.empty()) {}

  CompoundHistoryRewriter(std::string filename,
                          const dictionary::DictionaryInterface& dictionary,
                          const dictionary::UserDictionaryInterface& user)
      : CompoundHistoryRewriter(std::move(filename)) {
    dictionary_ = &dictionary;
    user_ = &user;
  }

  bool Sync() override {
    std::lock_guard<std::mutex> guard(mu_);
    return SaveLocked();
  }

  bool Reload() override {
    std::lock_guard<std::mutex> guard(mu_);
    if (filename_.empty() || !loaded_) return true;
    if (!SaveLocked()) return false;
    loaded_ = false;
    return LoadLocked();
  }

  void Finish(const ConversionRequest& request,
              const Segments& segments) override {
    std::lock_guard<std::mutex> guard(mu_);
    if (!Allowed(request) || request.effective_history_learning_level() !=
                                 config::Config::DEFAULT_HISTORY) {
      // Any other commit ends the previous commit's undo window, even
      // when this feature is off or the field forbids learning. Nothing
      // is recorded in read-only, no-history, incognito or secret
      // fields.
      history_.InvalidateUndo();
      return;
    }
    if (!LoadLocked()) {
      history_.InvalidateUndo();
      return;
    }
    // Natural two-segment commit: 自由 + 化 / 自由 + か.
    if (const auto key = Extract(request, segments, Segment::FIXED_VALUE)) {
      const auto ending = strings::Utf8ToUtf32(
          segments.conversion_segment(1).candidate(0).value);
      if (history_.Commit(*key, ending, segments.revert_id(),
                          CompoundHistory::Mode::kLearn, true)) {
        dirty_ = true;
      }
      return;
    }
    // Joined commit: the converter often produces 自由化 (and a chosen
    // pair candidate) as a single segment, so requiring two segments
    // would keep the pair from ever forming in natural input. Match
    // against already observed boundaries first; only then consider a
    // dictionary-validated boundary for a first observation.
    const auto joined = ExtractJoined(segments);
    if (!joined) {
      history_.InvalidateUndo();
      return;
    }
    const auto reading = strings::Utf8ToUtf32(joined->reading);
    const auto value = strings::Utf8ToUtf32(joined->value);
    bool observed_boundary = false;
    if (history_.CommitJoined(reading, value, segments.revert_id(),
                              CompoundHistory::Mode::kLearn,
                              &observed_boundary, !joined->may_infer)) {
      dirty_ = true;
      return;
    }
    if (joined->may_infer && !observed_boundary &&
        InferBoundaryAndCommit(request, reading, value,
                               segments.revert_id())) {
      dirty_ = true;
    }
  }

  bool ClearHistoryEntry(const Segments& segments, size_t segment_index,
                         int candidate_index) override {
    if (segment_index >= segments.segments_size()) return false;
    const Segment& segment = segments.segment(segment_index);
    if (!segment.is_valid_index(candidate_index)) return false;
    const converter::Candidate& candidate = segment.candidate(candidate_index);
    std::lock_guard<std::mutex> guard(mu_);
    if (!LoadLocked()) return false;
    if (!history_.EraseVariant(strings::Utf8ToUtf32(candidate.key),
                               strings::Utf8ToUtf32(candidate.value))) {
      return false;
    }
    dirty_ = true;
    return true;
  }

  bool Rewrite(const ConversionRequest& request,
               Segments* segments) const override {
    if (segments->conversion_segments_size() == 1 && Allowed(request)) {
      return PromoteAlternate(request, segments->mutable_conversion_segment(0));
    }
    if (!Allowed(request) || segments->conversion_segments_size() != 2) {
      return false;
    }
    Segment* first = segments->mutable_conversion_segment(0);
    const Segment& second = segments->conversion_segment(1);
    if (first->segment_type() != Segment::FREE ||
        second.segment_type() != Segment::FREE ||
        first->candidates_size() == 0 || second.candidates_size() == 0) {
      return false;
    }
    std::string reading(first->key());
    reading += second.key();
    if (reading.size() > 48) return false;
    auto key = Extract(request, *segments, Segment::FREE);
    std::vector<std::u32string> values;
    {
      std::lock_guard<std::mutex> guard(mu_);
      if (!LoadLocked()) return false;
      if (!key) {
        // A valid joined candidate can already be first. Its full reading
        // and span must agree with an observed pair and the current split.
        const auto& top = first->candidate(0);
        if (top.key != reading || top.effective_converted_segment_count() != 2 ||
            (top.attributes & (converter::Attribute::PARTIALLY_KEY_CONSUMED |
                               converter::Attribute::COMMAND_CANDIDATE |
                               converter::Attribute::TYPING_CORRECTION |
                               converter::Attribute::NO_MODIFICATION)) ||
            !Eligible(second.candidate(0), second)) {
          return false;
        }
        CompoundHistory::Boundary matched;
        if (history_.Alternate(strings::Utf8ToUtf32(reading),
                               strings::Utf8ToUtf32(top.value),
                               CompoundHistory::Mode::kReadOnly,
                               &matched).empty() ||
            matched.stem_reading != strings::Utf8ToUtf32(first->key()) ||
            matched.ending_reading != strings::Utf8ToUtf32(second.key())) {
          return false;
        }
        key = std::move(matched);
      }
      values = history_.Lookup(*key, CompoundHistory::Mode::kReadOnly);
    }
    if (values.size() != 2) return false;
    const std::string pair_values[2] = {strings::Utf32ToUtf8(values[0]),
                                        strings::Utf32ToUtf8(values[1])};
    // A surface match with a different key or covered span is not the
    // same candidate: selecting it would consume a different input range.
    std::vector<std::string> existing;
    existing.reserve(first->candidates_size());
    for (size_t i = 0; i < first->candidates_size(); ++i) {
      const auto& cand = first->candidate(i);
      const bool same_span = cand.key == reading &&
                             cand.effective_converted_segment_count() == 2;
      const bool is_pair = same_span &&
                           (cand.value == pair_values[0] ||
                            cand.value == pair_values[1]);
      existing.push_back(is_pair ? cand.value : std::string());
      const bool other_joined = same_span &&
          (cand.attributes & converter::Attribute::NO_LEARNING) &&
          !Protected(cand);
      if (!is_pair && !other_joined && i < 3 &&
          (cand.effective_converted_segment_count() > 1 ||
           (i != 0 && Protected(cand)) ||
           (cand.attributes & (converter::Attribute::NO_MODIFICATION |
                               converter::Attribute::USER_DICTIONARY)))) {
        return false;
      }
    }
    const PairInsertionPlan plan =
        PlanPairInsertion(existing, pair_values[0], pair_values[1]);
    for (const auto& value : pair_values) {
      if (Suppressed(reading, value)) return false;
    }
    if (plan.missing.empty()) {
      if (plan.move_from < 0) return false;
      // Do not move a protected candidate or jump over one.
      for (int i = plan.move_to; i <= plan.move_from; ++i) {
        if (Protected(first->candidate(i))) return false;
      }
      first->move_candidate(plan.move_from, plan.move_to);
      return true;
    }
    // Prefer the converter’s POS. Only recover a missing ending by exact lookup.
    const std::string stem_utf8 = strings::Utf32ToUtf8(key->stem);
    std::vector<converter::Candidate> inserts;
    for (const int n : plan.missing) {
      converter::Candidate out;
      out.value = pair_values[n];
      if (Suppressed(reading, out.value)) return false;
      const auto& stem = first->candidate(0);
      const std::string suffix = out.value.substr(stem_utf8.size());
      bool found = false;
      for (size_t i = 0; i < second.candidates_size(); ++i) {
        const auto& end = second.candidate(i);
        if (end.value == suffix) {
          if (!Eligible(end, second)) return false;
          out.rid = end.rid;
          found = true;
          break;
        }
      }
      if (!found) {
        const auto rid = ResolveEnding(request, *key, out.value);
        if (!rid) return false;
        out.rid = *rid;
      }
      out.lid = stem.lid;
      out.key = reading;
      out.content_key = reading;
      out.content_value = out.value;
      out.cost = stem.cost;
      out.converted_segment_count = 2;
      out.attributes = converter::Attribute::NO_LEARNING;
      inserts.push_back(std::move(out));
    }
    int position = plan.insert_at;
    for (auto& candidate : inserts) {
      *first->insert_candidate(position++) = std::move(candidate);
    }
    return true;
  }

  void Revert(const Segments& segments) override {
    std::lock_guard<std::mutex> guard(mu_);
    if (loaded_ && history_.Revert(segments.revert_id())) dirty_ = true;
  }

  void Clear() override {
    std::lock_guard<std::mutex> guard(mu_);
    history_.Clear();
    loaded_ = true;
    if (!filename_.empty()) {
      dirty_ = !FileUtil::UnlinkIfExists(filename_).ok();
      (void)FileUtil::UnlinkIfExists(filename_ + ".tmp");
      if (dirty_) SaveLocked();
    }
  }

 private:
  static bool Protected(const converter::Candidate& c) {
    using A = converter::Attribute;
    return c.attributes & (A::NO_MODIFICATION | A::USER_DICTIONARY |
                           A::USER_HISTORY_PREDICTION |
                           A::USER_SEGMENT_HISTORY_REWRITER |
                           A::RERANKED | A::PARTIALLY_KEY_CONSUMED |
                           A::COMMAND_CANDIDATE | A::TYPING_CORRECTION);
  }

  static bool Eligible(const converter::Candidate& c, const Segment& s) {
    using A = converter::Attribute;
    return c.key == s.key() && c.effective_converted_segment_count() == 1 &&
           !(c.attributes & (A::NO_LEARNING | A::PARTIALLY_KEY_CONSUMED |
                             A::NO_MODIFICATION | A::COMMAND_CANDIDATE |
                             A::TYPING_CORRECTION));
  }

  static bool Allowed(const ConversionRequest& request) {
    return request.config().custom_compound_history() &&
           request.request_type() == ConversionRequest::CONVERSION &&
           !request.request().mixed_conversion() && !request.incognito_mode() &&
           request.context().input_field_type() == commands::Context::NORMAL &&
           request.effective_history_learning_level() != config::Config::NO_HISTORY &&
           request.config().use_history_suggest();
  }

  bool Suppressed(const std::string& reading, const std::string& value) const {
    return user_ && user_->IsSuppressedEntry(reading, value);
  }

  std::optional<uint16_t> ResolveEnding(
      const ConversionRequest& request, const CompoundHistory::Boundary& key,
      const std::string& target) const {
    if (!dictionary_) return std::nullopt;
    const auto reading = strings::Utf32ToUtf8(key.ending_reading);
    const auto suffix = target.substr(strings::Utf32ToUtf8(key.stem).size());
    if (Suppressed(reading, suffix)) return std::nullopt;
    std::optional<dictionary::Token> best;
    dictionary::InlineCallback callback;
    callback.OnToken([&](auto, auto, dictionary::Token token) {
      if (token.key == reading && token.value == suffix &&
          token.attributes == dictionary::Token::NONE && token.rid != 0 &&
          (!best || token.cost < best->cost ||
           (token.cost == best->cost && token.rid < best->rid))) {
        best = std::move(token);
      }
      return dictionary::DictionaryInterface::Callback::TRAVERSE_CONTINUE;
    });
    dictionary_->LookupExact(reading, request.options(), &callback);
    if (!best) return std::nullopt;
    return best->rid;
  }

  bool PromoteAlternate(const ConversionRequest& request, Segment* segment) const {
    using A = converter::Attribute;
    if (segment->segment_type() != Segment::FREE ||
        segment->candidates_size() == 0 || segment->key().size() > 48 ||
        segment->candidate(0).value.size() > 54) return false;
    const auto& top = segment->candidate(0);
    if (!Eligible(top, *segment) ||
        (top.attributes & A::USER_DICTIONARY)) return false;
    const auto reading = strings::Utf8ToUtf32(segment->key());
    const auto value = strings::Utf8ToUtf32(top.value);
    std::u32string other;
    CompoundHistory::Boundary boundary;
    {
      std::lock_guard<std::mutex> guard(mu_);
      if (!LoadLocked()) return false;
      other = history_.Alternate(reading, value, CompoundHistory::Mode::kReadOnly,
                                 &boundary);
    }
    if (other.empty()) return false;
    const auto target = strings::Utf32ToUtf8(other);
    if (Suppressed(top.key, target)) return false;
    // Protected or ineligible candidates ahead of the alternate are not
    // jumped over, but they no longer block promotion entirely: the
    // alternate is placed right after them. Candidates behind the
    // alternate do not matter.
    int insert_at = 1;
    for (size_t i = 1; i < segment->candidates_size(); ++i) {
      const auto& c = segment->candidate(i);
      if (c.value == target) {
        if (!Eligible(c, *segment) ||
            (c.attributes & (A::USER_DICTIONARY | A::USER_HISTORY_PREDICTION |
                             A::RERANKED))) {
          return false;
        }
        if (static_cast<int>(i) <= insert_at) return false;
        segment->move_candidate(static_cast<int>(i), insert_at);
        return true;
      }
      if (!Eligible(c, *segment) ||
          (c.attributes & (A::USER_DICTIONARY | A::USER_HISTORY_PREDICTION |
                           A::RERANKED))) {
        insert_at = static_cast<int>(i) + 1;
      }
    }
    const auto rid = ResolveEnding(request, boundary, target);
    if (!rid) return false;
    converter::Candidate out;
    out.key = top.key;
    out.content_key = out.key;
    out.value = target;
    out.content_value = target;
    out.lid = top.lid;
    out.rid = *rid;
    out.cost = top.cost;
    out.attributes = A::NO_LEARNING;
    *segment->insert_candidate(insert_at) = std::move(out);
    return true;
  }

  static std::optional<CompoundHistory::Boundary> Extract(
      const ConversionRequest& request, const Segments& segments,
      Segment::SegmentType type) {
    if (!Allowed(request) ||
        segments.conversion_segments_size() != 2) return std::nullopt;
    const auto& a = segments.conversion_segment(0);
    const auto& b = segments.conversion_segment(1);
    if (a.segment_type() != type || b.segment_type() != type ||
        a.candidates_size() == 0 || b.candidates_size() == 0 ||
        !Eligible(a.candidate(0), a) || !Eligible(b.candidate(0), b) ||
        a.key().size() + b.key().size() > 48 ||
        a.candidate(0).value.size() > 48 || b.candidate(0).value.size() > 6)
      return std::nullopt;
    return CompoundHistory::Boundary{strings::Utf8ToUtf32(a.key()),
                                     strings::Utf8ToUtf32(a.candidate(0).value),
                                     strings::Utf8ToUtf32(b.key())};
  }

  struct JoinedCommit {
    std::string reading;
    std::string value;
    // False for candidates this rewriter inserted (NO_LEARNING): they
    // may only be counted against an already observed boundary, never
    // used to infer a new one.
    bool may_infer;
  };

  // A joined commit is either a single fixed segment, or a pair
  // candidate (converted_segment_count == 2) chosen from the first of
  // two fixed segments.
  static std::optional<JoinedCommit> ExtractJoined(const Segments& segments) {
    using A = converter::Attribute;
    const size_t span = segments.conversion_segments_size();
    if (span == 0 || span > 2) return std::nullopt;
    const Segment& first = segments.conversion_segment(0);
    if (first.segment_type() != Segment::FIXED_VALUE ||
        first.candidates_size() == 0) {
      return std::nullopt;
    }
    const converter::Candidate& candidate = first.candidate(0);
    std::string reading(first.key());
    if (span == 2) {
      const Segment& second = segments.conversion_segment(1);
      if (second.segment_type() != Segment::FIXED_VALUE ||
          candidate.effective_converted_segment_count() != 2) {
        return std::nullopt;
      }
      reading += second.key();
    } else if (candidate.effective_converted_segment_count() != 1) {
      return std::nullopt;
    }
    if (candidate.key != reading || reading.empty() ||
        reading.size() > 48 || candidate.value.size() > 54 ||
        candidate.value == reading) {
      return std::nullopt;
    }
    const bool eligible = !(candidate.attributes &
                            (A::PARTIALLY_KEY_CONSUMED | A::NO_MODIFICATION |
                             A::COMMAND_CANDIDATE | A::TYPING_CORRECTION |
                             A::USER_DICTIONARY));
    if (!eligible) return std::nullopt;
    const bool may_infer = !(candidate.attributes & A::NO_LEARNING);
    return JoinedCommit{reading, candidate.value, may_infer};
  }

  // First observation of a joined form: accept a boundary only when the
  // dictionary independently contains both the stem (reading prefix ->
  // stem) and the ending (remaining reading -> ending), and exactly one
  // such boundary exists. This lets 開発者 / 開発社, which the converter
  // normally joins, form a pair without guessing splits for arbitrary
  // sentences. Runs at commit time, not per keystroke.
  bool InferBoundaryAndCommit(const ConversionRequest& request,
                              const std::u32string& reading,
                              const std::u32string& value,
                              uint64_t revert_id) {
    if (!dictionary_ || revert_id == 0 ||
        !CompoundHistory::IsReadingText(reading)) {
      return false;
    }
    struct CandidateBoundary {
      CompoundHistory::Boundary key;
      std::u32string ending;
    };
    std::optional<CandidateBoundary> found;
    for (size_t ending_size = 1; ending_size <= 2; ++ending_size) {
      if (value.size() <= ending_size + 1) continue;
      const auto stem = value.substr(0, value.size() - ending_size);
      const auto ending = value.substr(stem.size());
      if (!CompoundHistory::IsKanjiText(stem) ||
          (!CompoundHistory::IsKanjiText(ending) &&
           !CompoundHistory::IsReadingText(ending))) {
        continue;
      }
      const std::string stem_utf8 = strings::Utf32ToUtf8(stem);
      const std::string reading_utf8 = strings::Utf32ToUtf8(reading);
      dictionary::InlineCallback callback;
      std::vector<CompoundHistory::Boundary> stem_matches;
      callback.OnToken([&](auto, auto, dictionary::Token token) {
        using Callback = dictionary::DictionaryInterface::Callback;
        if (token.attributes != dictionary::Token::NONE ||
            token.value != stem_utf8 || token.key.empty() ||
            token.key.size() >= reading_utf8.size() ||
            reading_utf8.compare(0, token.key.size(), token.key) != 0) {
          return Callback::TRAVERSE_CONTINUE;
        }
        auto key = CompoundHistory::MakeBoundary(
            strings::Utf8ToUtf32(token.key), stem,
            strings::Utf8ToUtf32(reading_utf8.substr(token.key.size())));
        if (!key) return Callback::TRAVERSE_CONTINUE;
        // The ending must also be a real dictionary form for the
        // remaining reading, or the kana reading itself.
        if (!CompoundHistory::IsKanjiText(ending) &&
            ending != key->ending_reading) {
          return Callback::TRAVERSE_CONTINUE;
        }
        if (std::find(stem_matches.begin(), stem_matches.end(), *key) ==
            stem_matches.end()) {
          stem_matches.push_back(*key);
        }
        return Callback::TRAVERSE_CONTINUE;
      });
      dictionary_->LookupPrefix(reading_utf8, request.options(), &callback);
      for (const auto& key : stem_matches) {
        if (CompoundHistory::IsKanjiText(ending) &&
            !ResolveEnding(request, key, strings::Utf32ToUtf8(value))) {
          continue;
        }
        if (found && !(found->key == key)) return false;
        found = CandidateBoundary{key, ending};
      }
    }
    if (!found) return false;
    return history_.Commit(found->key, found->ending, revert_id,
                           CompoundHistory::Mode::kLearn, true);
  }

  bool LoadLocked() const {
    if (loaded_) return true;
    const auto status = FileUtil::FileExists(filename_);
    if (absl::IsNotFound(status)) {
      history_.Clear();
    } else {
      std::string bytes;
      if (!status.ok() || !storage::EncryptedStringStorage(filename_).Load(&bytes) ||
          !history_.Restore(bytes)) return false;
    }
    loaded_ = true;
    return true;
  }

  bool SaveLocked() {
    if (!dirty_ || filename_.empty()) return true;
    if (!storage::EncryptedStringStorage(filename_).Save(history_.Serialize()))
      return false;
    dirty_ = false;
    return true;
  }

  // Borrowed from engine::Modules, which outlives the rewriter.
  const dictionary::DictionaryInterface* dictionary_ = nullptr;
  const dictionary::UserDictionaryInterface* user_ = nullptr;
  const std::string filename_;
  mutable bool loaded_;
  bool dirty_ = false;
  mutable std::mutex mu_;
  mutable CompoundHistory history_;
};

}  // namespace mozc::experimental
#endif  // MOZC_REWRITER_COMPOUND_HISTORY_REWRITER_H_

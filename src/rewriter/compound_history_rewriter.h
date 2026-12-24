#ifndef MOZC_REWRITER_COMPOUND_HISTORY_REWRITER_H_
#define MOZC_REWRITER_COMPOUND_HISTORY_REWRITER_H_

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
    const auto key = Extract(request, segments, Segment::FIXED_VALUE);
    if (!key || request.effective_history_learning_level() !=
                    config::Config::DEFAULT_HISTORY) return;
    const auto ending = strings::Utf8ToUtf32(
        segments.conversion_segment(1).candidate(0).value);
    std::lock_guard<std::mutex> guard(mu_);
    if (!LoadLocked()) return;
    if (history_.Commit(*key, ending, segments.revert_id(),
                        CompoundHistory::Mode::kLearn, true)) dirty_ = true;
  }

  bool Rewrite(const ConversionRequest& request,
               Segments* segments) const override {
    if (segments->conversion_segments_size() == 1 && Allowed(request)) {
      return PromoteAlternate(request, segments->mutable_conversion_segment(0));
    }
    const auto key = Extract(request, *segments, Segment::FREE);
    if (!key) return false;
    const auto values = [&] {
      std::lock_guard<std::mutex> guard(mu_);
      if (!LoadLocked()) return std::vector<std::u32string>{};
      return history_.Lookup(*key, CompoundHistory::Mode::kReadOnly);
    }();
    if (values.size() != 2) return false;
    Segment* first = segments->mutable_conversion_segment(0);
    const Segment& second = segments->conversion_segment(1);
    const std::string reading = strings::Utf32ToUtf8(
        key->stem_reading + key->ending_reading);
    // Do not duplicate a multi-segment result provided by another predictor.
    for (size_t i = 0; i < first->candidates_size(); ++i) {
      const auto& cand = first->candidate(i);
      if (cand.effective_converted_segment_count() > 1 ||
          (cand.attributes & (converter::Attribute::NO_MODIFICATION |
                              converter::Attribute::USER_DICTIONARY))) {
        return false;
      }
    }
    // Prefer the converter’s POS. Only recover a missing ending by exact lookup.
    converter::Candidate pair[2];
    for (int n = 0; n < 2; ++n) {
      auto& out = pair[n];
      out.value = strings::Utf32ToUtf8(values[n]);
      if (Suppressed(reading, out.value)) return false;
      const auto& stem = first->candidate(0);
      const std::string suffix = out.value.substr(stem.value.size());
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
    }
    *first->insert_candidate(1) = pair[0];
    *first->insert_candidate(2) = pair[1];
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
    for (size_t i = 1; i < segment->candidates_size(); ++i) {
      const auto& c = segment->candidate(i);
      if (!Eligible(c, *segment) ||
          (c.attributes & (A::USER_DICTIONARY | A::USER_HISTORY_PREDICTION |
                           A::RERANKED))) return false;
      if (c.value != target) continue;
      if (i == 1) return false;
      segment->move_candidate(static_cast<int>(i), 1);
      return true;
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
    *segment->insert_candidate(1) = std::move(out);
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

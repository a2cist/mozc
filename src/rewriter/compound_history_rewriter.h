#ifndef MOZC_REWRITER_COMPOUND_HISTORY_REWRITER_H_
#define MOZC_REWRITER_COMPOUND_HISTORY_REWRITER_H_

#include <mutex>
#include <optional>
#include <string>

#include "base/strings/unicode.h"
#include "converter/attribute.h"
#include "converter/candidate.h"
#include "converter/segments.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "request/conversion_request.h"
#include "rewriter/compound_history.h"
#include "rewriter/rewriter_interface.h"

namespace mozc::experimental {

class CompoundHistoryRewriter final : public RewriterInterface {
 public:
  void Finish(const ConversionRequest& request,
              const Segments& segments) override {
    const auto key = Extract(request, segments, Segment::FIXED_VALUE);
    if (!key || request.effective_history_learning_level() !=
                    config::Config::DEFAULT_HISTORY) return;
    const auto ending = strings::Utf8ToUtf32(
        segments.conversion_segment(1).candidate(0).value);
    std::lock_guard<std::mutex> guard(mu_);
    history_.Commit(*key, ending, segments.revert_id(),
                    CompoundHistory::Mode::kLearn, true);
  }

  bool Rewrite(const ConversionRequest& request,
               Segments* segments) const override {
    const auto key = Extract(request, *segments, Segment::FREE);
    if (!key) return false;
    const auto values = [&] {
      std::lock_guard<std::mutex> guard(mu_);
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
    // Only reuse endings available in this conversion. Copy the matching
    // right POS rather than borrowing the POS of a different suffix.
    converter::Candidate pair[2];
    for (int n = 0; n < 2; ++n) {
      auto& out = pair[n];
      out.value = strings::Utf32ToUtf8(values[n]);
      const auto& stem = first->candidate(0);
      const std::string suffix = out.value.substr(stem.value.size());
      bool found = false;
      for (size_t i = 0; i < second.candidates_size(); ++i) {
        const auto& end = second.candidate(i);
        if (end.value == suffix && Eligible(end, second)) {
          out.rid = end.rid;
          found = true;
          break;
        }
      }
      if (!found) return false;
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
    history_.Revert(segments.revert_id());
  }

  void Clear() override {
    std::lock_guard<std::mutex> guard(mu_);
    history_.Clear();
  }

 private:
  static bool Eligible(const converter::Candidate& c, const Segment& s) {
    using A = converter::Attribute;
    return c.key == s.key() && c.effective_converted_segment_count() == 1 &&
           !(c.attributes & (A::NO_LEARNING | A::PARTIALLY_KEY_CONSUMED |
                             A::NO_MODIFICATION | A::COMMAND_CANDIDATE |
                             A::TYPING_CORRECTION));
  }

  static std::optional<CompoundHistory::Boundary> Extract(
      const ConversionRequest& request, const Segments& segments,
      Segment::SegmentType type) {
    if (!request.config().custom_compound_history() ||
        request.request_type() != ConversionRequest::CONVERSION ||
        request.request().mixed_conversion() || request.incognito_mode() ||
        request.context().input_field_type() != commands::Context::NORMAL ||
        request.effective_history_learning_level() == config::Config::NO_HISTORY ||
        !request.config().use_history_suggest() ||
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

  mutable std::mutex mu_;
  CompoundHistory history_;
};

}  // namespace mozc::experimental
#endif  // MOZC_REWRITER_COMPOUND_HISTORY_REWRITER_H_

#ifndef MOZC_REWRITER_ROMAJI_TYPO_REWRITER_H_
#define MOZC_REWRITER_ROMAJI_TYPO_REWRITER_H_

#include <algorithm>
#include <string>
#include <utility>

#include "base/strings/japanese.h"
#include "base/util.h"
#include "composer/composer.h"
#include "converter/attribute.h"
#include "converter/segments.h"
#include "dictionary/dictionary_interface.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "request/conversion_request.h"
#include "rewriter/rewriter_interface.h"
#include "rewriter/romaji_edits.h"
#include "rewriter/romaji_typo_score.h"

namespace mozc::experimental {

class RomajiTypoRewriter final : public RewriterInterface {
 public:
  explicit RomajiTypoRewriter(const dictionary::DictionaryInterface& dict)
      : dict_(dict) {}

  bool Rewrite(const ConversionRequest& request,
               Segments* segments) const override {
    if (!request.config().custom_romaji_typos() ||
        request.request_type() != ConversionRequest::CONVERSION ||
        request.request().mixed_conversion() || request.incognito_mode() ||
        request.context().input_field_type() != commands::Context::NORMAL ||
        request.config().preedit_method() != config::Config::ROMAN ||
        !request.config().custom_roman_table().empty() ||
        segments->conversion_segments_size() != 1) return false;
    auto* segment = segments->mutable_conversion_segment(0);
    if (segment->segment_type() != Segment::FREE ||
        segment->candidates_size() == 0 || segment->key() != request.key())
      return false;
    const auto raw = request.composer().GetRawString();
    const auto edits = RomajiEdits(raw);
    if (edits.empty()) return false;
    // Restrict suggestions to suspicious mixed input or a literal fallback.
    const auto& first = segment->candidate(0);
    if (first.value != segment->key() &&
        !Util::ContainsScriptType(segment->key(), Util::ALPHABET)) return false;
    using A = converter::Attribute;
    for (size_t i = 0; i < segment->candidates_size(); ++i) {
      const auto& c = segment->candidate(i);
      if (c.attributes & (A::USER_DICTIONARY | A::USER_HISTORY_PREDICTION |
                          A::NO_MODIFICATION | A::PARTIALLY_KEY_CONSUMED |
                          A::RERANKED | A::TYPING_CORRECTION)) return false;
    }
    dictionary::Token best;
    int best_edit = kReject;
    for (const auto& edit : edits) {
      const auto reading = japanese::RomanjiToHiragana(edit);
      if (reading.empty() || reading == segment->key() ||
          !Util::IsScriptType(reading, Util::HIRAGANA)) continue;
      const int cost = TypoScore(raw, edit);
      if (cost >= kReject || cost > best_edit) continue;
      dictionary::InlineCallback callback;
      callback.OnToken([&](auto, auto, dictionary::Token token) {
        using Callback = dictionary::DictionaryInterface::Callback;
        if (token.key != reading || token.value.empty() ||
            token.attributes != dictionary::Token::NONE)
          return Callback::TRAVERSE_CONTINUE;
        if (cost < best_edit || token.cost < best.cost) {
          best = std::move(token);
          best_edit = cost;
        }
        return Callback::TRAVERSE_CONTINUE;
      });
      dict_.LookupExact(reading, request.options(), &callback);
    }
    if (best_edit == kReject) return false;
    for (size_t i = 0; i < segment->candidates_size(); ++i)
      if (segment->candidate(i).value == best.value) return false;
    auto* out = segment->insert_candidate(
        static_cast<int>(std::min<size_t>(2, segment->candidates_size())));
    out->key = std::string(segment->key());
    out->content_key = out->key;
    out->value = best.value;
    out->content_value = best.value;
    out->lid = best.lid;
    out->rid = best.rid;
    out->cost = best.cost;
    out->description = "入力補正";
    out->attributes = A::TYPING_CORRECTION | A::NO_LEARNING;
    return true;
  }

 private:
  const dictionary::DictionaryInterface& dict_;
};

}  // namespace mozc::experimental
#endif  // MOZC_REWRITER_ROMAJI_TYPO_REWRITER_H_

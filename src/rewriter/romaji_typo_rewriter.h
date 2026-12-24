#ifndef MOZC_REWRITER_ROMAJI_TYPO_REWRITER_H_
#define MOZC_REWRITER_ROMAJI_TYPO_REWRITER_H_

#include <algorithm>
#include <cstdint>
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
        segments->conversion_segments_size() == 0 ||
        segments->conversion_segments_size() > 4) return false;
    const auto span = segments->conversion_segments_size();
    auto* segment = segments->mutable_conversion_segment(0);
    const bool mixed = Util::ContainsScriptType(request.key(), Util::ALPHABET);
    if (span > 1 && !mixed) return false;
    using A = converter::Attribute;
    std::string full_key;
    for (size_t n = 0; n < span; ++n) {
      const auto& part = segments->conversion_segment(n);
      if (part.segment_type() != Segment::FREE ||
          part.candidates_size() == 0 || part.key().empty()) return false;
      full_key.append(part.key().data(), part.key().size());
      for (size_t i = 0; i < part.candidates_size(); ++i) {
        const auto& c = part.candidate(i);
        if (c.effective_converted_segment_count() != 1 ||
            (c.attributes & (A::USER_DICTIONARY | A::USER_HISTORY_PREDICTION |
                             A::NO_MODIFICATION | A::PARTIALLY_KEY_CONSUMED |
                             A::RERANKED | A::TYPING_CORRECTION))) return false;
      }
    }
    if (full_key != request.key() ||
        (!mixed && segment->candidate(0).value != full_key)) return false;
    const auto raw = request.composer().GetRawString();
    const auto edits = RomajiEdits(raw, mixed);
    if (edits.empty()) return false;
    // A literal first choice can also be a correct dictionary word.
    // Keep its candidates intact even if a nearby spelling is cheaper.
    if (!mixed) {
      bool exact = false;
      dictionary::InlineCallback original;
      original.OnToken([&](auto, auto, dictionary::Token token) {
        using Callback = dictionary::DictionaryInterface::Callback;
        if (token.key != full_key || token.value.empty())
          return Callback::TRAVERSE_CONTINUE;
        exact = true;
        return Callback::TRAVERSE_DONE;
      });
      dict_.LookupExact(full_key, request.options(), &original);
      if (exact) return false;
    }
    dictionary::Token best;
    int best_edit = kReject;
    for (const auto& edit : edits) {
      const auto reading = japanese::RomanjiToHiragana(edit);
      if (reading.empty() || reading == full_key ||
          !Util::IsScriptType(reading, Util::HIRAGANA)) continue;
      int cost = -1;
      dictionary::InlineCallback callback;
      callback.OnToken([&](auto, auto, dictionary::Token token) {
        using Callback = dictionary::DictionaryInterface::Callback;
        if (token.key != reading || token.value.empty() ||
            token.attributes != dictionary::Token::NONE)
          return Callback::TRAVERSE_CONTINUE;
        if (cost < 0) cost = TypoScore(raw, edit);
        if (cost >= kReject || cost > best_edit) return Callback::TRAVERSE_DONE;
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
    out->key = full_key;
    out->converted_segment_count = static_cast<uint32_t>(span);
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

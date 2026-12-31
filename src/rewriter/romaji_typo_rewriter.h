#ifndef MOZC_REWRITER_ROMAJI_TYPO_REWRITER_H_
#define MOZC_REWRITER_ROMAJI_TYPO_REWRITER_H_

#include <algorithm>
#include <cstdint>
#include <string>
#include <unordered_set>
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

  int capability(const ConversionRequest& request) const override {
    // Without this the rewriter is only called for explicit
    // conversion and the suggestion path below never runs.
    return request.config().custom_romaji_typos() ? ALL : NOT_AVAILABLE;
  }

  bool Rewrite(const ConversionRequest& request,
               Segments* segments) const override {
    // Explicit conversion, plus suggestion/prediction under the same
    // literal-top-candidate guards below (a predicted completion as
    // the top candidate therefore never triggers a correction).
    if (!request.config().custom_romaji_typos() ||
        (request.request_type() != ConversionRequest::CONVERSION &&
         request.request_type() != ConversionRequest::SUGGESTION &&
         request.request_type() != ConversionRequest::PREDICTION) ||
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
    const bool predicting =
        request.request_type() != ConversionRequest::CONVERSION;
    // A single literal Japanese preedit may contain a stray Latin key.
    // Allow that in suggestions, but never repair a shortened prediction
    // key, a partial composition, pure Latin input, or multiple segments.
    if (predicting &&
        (span != 1 ||
         request.key() != request.composer().GetQueryForConversion() ||
         request.composer().GetCursor() != request.composer().GetLength() ||
         (mixed && !Util::ContainsScriptType(request.key(), Util::HIRAGANA)))) {
      return false;
    }
    using A = converter::Attribute;
    std::string full_key;
    for (size_t n = 0; n < span; ++n) {
      const auto& part = segments->conversion_segment(n);
      if (part.segment_type() != Segment::FREE ||
          part.candidates_size() == 0 || part.key().empty()) return false;
      full_key.append(part.key().data(), part.key().size());
      // Only candidates the insertion would disturb are protected: the
      // top candidate of every segment and the first segment's top
      // three. A protected candidate far down the list must not block
      // the correction.
      const size_t checked =
          n == 0 ? std::min<size_t>(part.candidates_size(), 3) : 1;
      for (size_t i = 0; i < checked; ++i) {
        const auto& c = part.candidate(i);
        // A multi-segment NO_LEARNING candidate was inserted by
        // another custom rewriter (compound pair, joined katakana);
        // it must not block correction when all features are on.
        if (c.effective_converted_segment_count() > 1 &&
            (c.attributes & A::NO_LEARNING) &&
            !(c.attributes & A::TYPING_CORRECTION)) {
          continue;
        }
        if (c.effective_converted_segment_count() != 1 ||
            (c.attributes & (A::USER_DICTIONARY | A::USER_HISTORY_PREDICTION |
                             A::NO_MODIFICATION | A::PARTIALLY_KEY_CONSUMED |
                             A::RERANKED | A::TYPING_CORRECTION))) return false;
      }
    }
    if (full_key != request.key() ||
        ((!mixed || predicting) && segment->candidate(0).value != full_key)) {
      return false;
    }
    const auto raw = request.composer().GetRawString();
    // Suggestion runs per keystroke; keep its search shorter than the
    // explicit-conversion search.
    if (predicting && raw.size() > 16) {
      return false;
    }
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
    std::unordered_set<std::string> seen_readings;
    for (const auto& edit : edits) {
      // Edits arrive in ascending score order: once the score exceeds
      // the best correction found, no later edit can win.
      const int cost = TypoScore(raw, edit);
      if (cost > best_edit) break;
      const auto reading = japanese::RomanjiToHiragana(edit);
      if (reading.empty() || reading == full_key ||
          !Util::IsScriptType(reading, Util::HIRAGANA) ||
          !seen_readings.insert(reading).second) {
        continue;
      }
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

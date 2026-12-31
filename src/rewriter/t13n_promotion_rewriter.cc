// Copyright 2010-2021, Google Inc.
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are
// met:
//
//     * Redistributions of source code must retain the above copyright
// notice, this list of conditions and the following disclaimer.
//     * Redistributions in binary form must reproduce the above
// copyright notice, this list of conditions and the following disclaimer
// in the documentation and/or other materials provided with the
// distribution.
//     * Neither the name of Google Inc. nor the names of its
// contributors may be used to endorse or promote products derived from
// this software without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
// "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
// LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
// A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
// OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
// SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
// LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
// DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
// THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
// (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
// OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

#include "rewriter/t13n_promotion_rewriter.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>

#include "absl/container/flat_hash_set.h"
#include "absl/strings/string_view.h"
#include "base/util.h"
#include "composer/composer.h"
#include "converter/attribute.h"
#include "converter/candidate.h"
#include "converter/segments.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "request/conversion_request.h"
#include "rewriter/rewriter_interface.h"
#include "rewriter/rewriter_util.h"
#include "transliteration/transliteration.h"

namespace mozc {

namespace {

// The insertion offset for T13N candidates.
// Only one of Latin T13n candidates (width, case variants for Latin character
// keys) and katakana T13n candidates (Katakana variants for other keys) will
// be promoted.
constexpr size_t kLatinT13nOffset = 3;

bool IsLatinInputMode(const ConversionRequest& request) {
  return request.composer().GetInputMode() == transliteration::HALF_ASCII ||
         request.composer().GetInputMode() == transliteration::FULL_ASCII;
}

bool MaybeInsertLatinT13n(Segment* segment) {
  if (segment->meta_candidates_size() <=
      transliteration::FULL_ASCII_CAPITALIZED) {
    return false;
  }

  const size_t insert_pos =
      RewriterUtil::CalculateInsertPosition(*segment, kLatinT13nOffset);

  absl::flat_hash_set<absl::string_view> seen;
  for (size_t i = 0; i < insert_pos; ++i) {
    seen.insert(segment->candidate(i).value);
  }

  static constexpr transliteration::TransliterationType kLatinT13nTypes[] = {
      transliteration::HALF_ASCII,
      transliteration::HALF_ASCII_UPPER,
      transliteration::HALF_ASCII_LOWER,
      transliteration::HALF_ASCII_CAPITALIZED,
      transliteration::FULL_ASCII,
      transliteration::FULL_ASCII_UPPER,
      transliteration::FULL_ASCII_LOWER,
      transliteration::FULL_ASCII_CAPITALIZED,
  };

  size_t pos = insert_pos;
  for (const auto t13n_type : kLatinT13nTypes) {
    const converter::Candidate& t13n_candidate =
        segment->meta_candidate(t13n_type);
    auto [it, inserted] = seen.insert(t13n_candidate.value);
    if (!inserted) {
      continue;
    }
    *(segment->insert_candidate(pos)) = t13n_candidate;
    ++pos;
  }
  return pos != insert_pos;
}

// Inserts or promote Katakana candidate at `insert_pos`.
// promotes Katakana candidate if `segment` already contains Katakana.
// Katakana candidate is searched from `start_offset`.
// When no Katakana is found, `katakana_candidate` is inserted.
void InsertKatakana(int start_offset, int insert_pos,
                    const converter::Candidate& katakana_candidate,
                    Segment* segment) {
  int katakana_index = -1;
  for (int i = start_offset; i < segment->candidates_size(); ++i) {
    if (segment->candidate(i).value == katakana_candidate.value) {
      katakana_index = i;
      break;
    }
  }

  if (katakana_index >= 0) {
    segment->move_candidate(katakana_index, insert_pos);
  } else {
    *(segment->insert_candidate(insert_pos)) = katakana_candidate;
  }
}

bool MaybePromoteKatakanaWithStaticOffset(
    const commands::DecoderExperimentParams& params,
    const converter::Candidate& katakana_candidate, Segment* segment) {
  if (params.katakana_promotion_offset() < 0) {
    return false;
  }

  const int katakana_t13n_offset = params.katakana_promotion_offset();

  // Katakana candidate already appears at lower than katakana_t13n_offset.
  for (size_t i = 0;
       i < std::min<int>(segment->candidates_size(), katakana_t13n_offset);
       ++i) {
    // No need to promote or insert.
    if (segment->candidate(i).value == katakana_candidate.value) {
      return false;
    }
  }

  const size_t insert_pos =
      RewriterUtil::CalculateInsertPosition(*segment, katakana_t13n_offset);

  InsertKatakana(katakana_t13n_offset, insert_pos, katakana_candidate, segment);

  return true;
}

bool MaybePromoteKatakana(const ConversionRequest& request, Segment* segment) {
  if (segment->meta_candidates_size() <= transliteration::FULL_KATAKANA) {
    return false;
  }

  const auto& params = request.request().decoder_experiment_params();
  const converter::Candidate& katakana_candidate =
      segment->meta_candidate(transliteration::FULL_KATAKANA);

  return MaybePromoteKatakanaWithStaticOffset(params, katakana_candidate,
                                              segment);
}

// Inspect only the immediate suffix. Never store surrounding text.
bool FollowsKatakana(absl::string_view left) {
  absl::string_view rest;
  char32_t last;
  if (!Util::SplitLastChar32(left, &rest, &last)) return false;
  if (last == U'・') {
    left = rest;
    if (!Util::SplitLastChar32(left, &rest, &last)) return false;
  }
  char32_t prev;
  left = rest;
  if (!Util::SplitLastChar32(left, &rest, &prev)) return false;
  const auto letter = [](char32_t c) { return c >= U'ァ' && c <= U'ヺ'; };
  if (letter(prev)) return letter(last) || last == U'ー';
  char32_t before;
  return prev == U'ー' && letter(last) &&
         Util::SplitLastChar32(rest, nullptr, &before) && letter(before);
}

// Conservative desktop heuristic: keep the top literal candidate and offer
// full-width katakana next to it only when there is little evidence of a
// known word. This is not a dictionary membership test.
bool MaybePromoteDesktopKatakana(const ConversionRequest& request,
                                 Segment* segment) {
  if (!request.config().custom_desktop_katakana_promotion() ||
      !request.config().use_t13n_conversion() ||
      request.request_type() == ConversionRequest::PARTIAL_PREDICTION ||
      request.request_type() == ConversionRequest::PARTIAL_SUGGESTION ||
      IsLatinInputMode(request) || segment->candidates_size() == 0 ||
      segment->meta_candidates_size() <= transliteration::FULL_KATAKANA) {
    return false;
  }
  const auto key = segment->key();
  const auto length = Util::CharsLen(key);
  size_t minimum = 4;
  switch (request.config().custom_katakana_strength()) {
    case config::Config::KATAKANA_WEAK:
      minimum = 5;
      break;
    case config::Config::KATAKANA_STRONG:
      minimum = 3;
      break;
    default:
      break;
  }
  if (length + 1 < minimum || !Util::IsScriptType(key, Util::HIRAGANA)) {
    return false;
  }
  // Only inspect context if it can change the decision.
  if (length < minimum &&
      (request.incognito_mode() ||
       request.context().input_field_type() != commands::Context::NORMAL ||
       !FollowsKatakana(request.context().preceding_text()))) {
    return false;
  }
  const converter::Candidate& katakana =
      segment->meta_candidate(transliteration::FULL_KATAKANA);
  if (katakana.key != key || katakana.value.empty() ||
      !Util::IsScriptType(katakana.value, Util::KATAKANA)) {
    return false;
  }
  constexpr uint32_t kProtected =
      converter::Attribute::USER_HISTORY_PREDICTION |
      converter::Attribute::USER_SEGMENT_HISTORY_REWRITER |
      converter::Attribute::RERANKED | converter::Attribute::USER_DICTIONARY |
      converter::Attribute::PARTIALLY_KEY_CONSUMED |
      converter::Attribute::NO_MODIFICATION;
  const auto& first = segment->candidate(0);
  if (first.key != key || first.value != key ||
      first.effective_converted_segment_count() != 1) {
    return false;
  }
  for (size_t i = 0; i < segment->candidates_size() && i < 3; ++i) {
    const auto& candidate = segment->candidate(i);
    // Only the positions promotion would disturb are protected; a
    // protected candidate far down the list must not block it.
    if (candidate.attributes & kProtected) {
      return false;
    }
    if (candidate.value != key && candidate.value != katakana.value) {
      return false;
    }
  }
  for (size_t i = 0; i < segment->candidates_size(); ++i) {
    const auto& candidate = segment->candidate(i);
    if (candidate.value != katakana.value) {
      continue;
    }
    if (i <= 1 || candidate.key != key ||
        candidate.effective_converted_segment_count() != 1 ||
        (candidate.attributes & kProtected)) {
      return false;
    }
    segment->move_candidate(i, 1);
    return true;
  }
  *segment->insert_candidate(1) = katakana;
  return true;
}

// An unknown word is sometimes split into two segments (ぐらん+ぜる),
// neither fragment long enough on its own. When both fragments look
// unknown by the same conservative test as the single-segment path,
// offer the joined katakana form as a two-segment candidate. A known
// word or protected candidate near the top of either fragment blocks
// this, so ordinary two-segment sentences are untouched.
bool MaybePromoteDesktopKatakanaJoined(const ConversionRequest& request,
                                       Segments* segments) {
  if (!request.config().custom_desktop_katakana_promotion() ||
      !request.config().use_t13n_conversion() ||
      request.request_type() == ConversionRequest::PARTIAL_PREDICTION ||
      request.request_type() == ConversionRequest::PARTIAL_SUGGESTION ||
      IsLatinInputMode(request) ||
      segments->conversion_segments_size() != 2) {
    return false;
  }
  size_t minimum = 4;
  switch (request.config().custom_katakana_strength()) {
    case config::Config::KATAKANA_WEAK:
      minimum = 5;
      break;
    case config::Config::KATAKANA_STRONG:
      minimum = 3;
      break;
    default:
      break;
  }
  constexpr uint32_t kProtected =
      converter::Attribute::USER_HISTORY_PREDICTION |
      converter::Attribute::USER_SEGMENT_HISTORY_REWRITER |
      converter::Attribute::RERANKED | converter::Attribute::USER_DICTIONARY |
      converter::Attribute::PARTIALLY_KEY_CONSUMED |
      converter::Attribute::NO_MODIFICATION;
  std::string reading;
  std::string katakana_value;
  size_t length = 0;
  for (size_t n = 0; n < 2; ++n) {
    const Segment& segment = segments->conversion_segment(n);
    if (segment.segment_type() != Segment::FREE ||
        segment.candidates_size() == 0 ||
        segment.meta_candidates_size() <= transliteration::FULL_KATAKANA ||
        !Util::IsScriptType(segment.key(), Util::HIRAGANA)) {
      return false;
    }
    const converter::Candidate& katakana =
        segment.meta_candidate(transliteration::FULL_KATAKANA);
    if (katakana.key != segment.key() || katakana.value.empty() ||
        !Util::IsScriptType(katakana.value, Util::KATAKANA)) {
      return false;
    }
    const auto& first = segment.candidate(0);
    if (first.key != segment.key() || first.value != segment.key() ||
        first.effective_converted_segment_count() != 1) {
      return false;
    }
    for (size_t i = 0; i < segment.candidates_size() && i < 3; ++i) {
      const auto& candidate = segment.candidate(i);
      if ((candidate.attributes & kProtected) ||
          (candidate.value != segment.key() &&
           candidate.value != katakana.value)) {
        return false;
      }
    }
    reading += segment.key();
    katakana_value += katakana.value;
    length += Util::CharsLen(segment.key());
  }
  if (length + 1 < minimum) return false;
  if (length < minimum &&
      (request.incognito_mode() ||
       request.context().input_field_type() != commands::Context::NORMAL ||
       !FollowsKatakana(request.context().preceding_text()))) {
    return false;
  }
  Segment* first = segments->mutable_conversion_segment(0);
  for (size_t i = 0; i < first->candidates_size(); ++i) {
    const auto& candidate = first->candidate(i);
    if (candidate.value != katakana_value) continue;
    if (i <= 1 || (candidate.attributes & kProtected)) return false;
    first->move_candidate(i, 1);
    return true;
  }
  converter::Candidate joined =
      first->meta_candidate(transliteration::FULL_KATAKANA);
  joined.key = reading;
  joined.content_key = reading;
  joined.value = katakana_value;
  joined.content_value = katakana_value;
  joined.converted_segment_count = 2;
  joined.attributes |= converter::Attribute::NO_LEARNING;
  *first->insert_candidate(1) = std::move(joined);
  return true;
}

bool MaybePromoteT13n(const ConversionRequest& request, Segment* segment) {
  if (IsLatinInputMode(request) || Util::IsAscii(segment->key())) {
    return MaybeInsertLatinT13n(segment);
  }
  return MaybePromoteKatakana(request, segment);
}

}  // namespace

T13nPromotionRewriter::T13nPromotionRewriter() = default;

T13nPromotionRewriter::~T13nPromotionRewriter() = default;

bool T13nPromotionRewriter::Rewrite(const ConversionRequest& request,
                                    Segments* segments) const {
  if (!request.request().mixed_conversion()) {
    if (segments->conversion_segments_size() == 1) {
      return MaybePromoteDesktopKatakana(
          request, segments->mutable_conversion_segment(0));
    }
    // Two unknown fragments may be one split unknown word; anything
    // longer is treated as a sentence and left alone.
    return MaybePromoteDesktopKatakanaJoined(request, segments);
  }
  bool modified = false;
  for (Segment& segment : segments->conversion_segments()) {
    modified |= MaybePromoteT13n(request, &segment);
  }
  return modified;
}

}  // namespace mozc

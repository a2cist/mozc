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

#include <cstddef>
#include <memory>
#include <string>

#include "absl/strings/string_view.h"
#include "composer/composer.h"
#include "converter/attribute.h"
#include "converter/candidate.h"
#include "converter/segments.h"
#include "data_manager/testing/test_data_manager.h"
#include "dictionary/pos_matcher.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "request/conversion_request.h"
#include "request/request_test_util.h"
#include "rewriter/rewriter_interface.h"
#include "rewriter/transliteration_rewriter.h"
#include "testing/gunit.h"
#include "testing/mozctest.h"
#include "transliteration/transliteration.h"

namespace mozc {
namespace {

void AddCandidateWithValue(const absl::string_view value, Segment* segment) {
  converter::Candidate* candidate = segment->add_candidate();
  candidate->key = segment->key();
  candidate->content_key = segment->key();
  candidate->value = std::string(value);
  candidate->content_value = std::string(value);
}

// Returns -1 if not found.
int GetCandidateIndexByValue(const absl::string_view value,
                             const Segment& segment) {
  for (size_t i = 0; i < segment.candidates_size(); ++i) {
    if (segment.candidate(i).value == value) {
      return i;
    }
  }
  return -1;
}

class T13nPromotionRewriterTest : public testing::TestWithTempUserProfile {
 protected:
  void SetUp() override {
    t13n_rewriter_ = std::make_unique<TransliterationRewriter>(
        dictionary::PosMatcher(test_data_manager_.GetPosMatcherData()));

    composer_ = composer::Composer();
    mobile_request_ = commands::Request();

    request_test_util::FillMobileRequest(&mobile_request_);
    composer_.SetRequest(std::make_shared<commands::Request>(mobile_request_));
  }

  ConversionRequest CreateMobileConversionRequest() const {
    return ConversionRequestBuilder()
        .SetComposer(composer_)
        .SetRequest(mobile_request_)
        .Build();
  }

  std::unique_ptr<TransliterationRewriter> t13n_rewriter_;
  composer::Composer composer_;
  commands::Request mobile_request_;

 private:
  const testing::TestDataManager test_data_manager_;
};

// A synthetic unknown word, with explicitly supplied transliteration
// metadata, isolates the desktop ranking policy from dictionary changes.
Segment* MakeDesktopUnknownSegment(Segments* segments) {
  Segment* segment = segments->push_back_segment();
  segment->set_key("ぐらんぜる");
  AddCandidateWithValue("ぐらんぜる", segment);
  auto* meta = segment->mutable_meta_candidates();
  meta->resize(transliteration::NUM_T13N_TYPES);
  auto& katakana = meta->at(transliteration::FULL_KATAKANA);
  katakana.key = segment->key();
  katakana.content_key = katakana.key;
  katakana.value = "グランゼル";
  katakana.content_value = katakana.value;
  return segment;
}

ConversionRequest CreateDesktopPromotionRequest() {
  config::Config config;
  config.set_custom_desktop_katakana_promotion(true);
  composer::Composer composer;
  composer.SetInputMode(transliteration::HIRAGANA);
  composer.SetPreeditTextForTestOnly("ぐらんぜる");
  return ConversionRequestBuilder()
      .SetComposer(composer)
      .SetConfig(config)
      .Build();
}

TEST_F(T13nPromotionRewriterTest, DesktopKatakanaStrengthThresholds) {
  const T13nPromotionRewriter rewriter;
  using Config = config::Config;
  struct Sample {
    const char* key;
    const char* value;
    int length;
  };
  const Sample samples[] = {{"ぜ", "ゼ", 1}, {"ぜる", "ゼル", 2},
                            {"ぜると", "ゼルト", 3}, {"ぜるとす", "ゼルトス", 4},
                            {"ぐらんぜる", "グランゼル", 5}};
  for (auto strength : {Config::KATAKANA_WEAK, Config::KATAKANA_STANDARD,
                        Config::KATAKANA_STRONG}) {
    Config config;
    config.set_custom_desktop_katakana_promotion(true);
    config.set_custom_katakana_strength(strength);
    const int minimum = strength == Config::KATAKANA_WEAK ? 5
                        : strength == Config::KATAKANA_STRONG ? 3 : 4;
    for (bool continuation : {false, true}) {
      commands::Context context;
      if (continuation) context.set_preceding_text("グラン・");
      for (const auto& sample : samples) {
        SCOPED_TRACE(sample.key);
        SCOPED_TRACE(minimum);
        SCOPED_TRACE(continuation);
        composer::Composer composer;
        composer.SetInputMode(transliteration::HIRAGANA);
        composer.SetPreeditTextForTestOnly(sample.key);
        const auto request = ConversionRequestBuilder()
                                 .SetConfig(config)
                                 .SetComposer(composer)
                                 .SetContext(context)
                                 .SetRequestType(ConversionRequest::CONVERSION)
                                 .Build();
        Segments segments;
        auto* segment = segments.push_back_segment();
        segment->set_key(sample.key);
        AddCandidateWithValue(sample.key, segment);
        auto* meta = segment->mutable_meta_candidates();
        meta->resize(transliteration::NUM_T13N_TYPES);
        auto& katakana = meta->at(transliteration::FULL_KATAKANA);
        katakana.key = sample.key;
        katakana.value = sample.value;
        const bool promote = sample.length >= minimum - (continuation ? 1 : 0);
        ASSERT_EQ(rewriter.Rewrite(request, &segments), promote);
        EXPECT_EQ(segment->candidate(0).value, sample.key);
        ASSERT_EQ(segment->candidates_size(), promote ? 2 : 1);
        if (promote) EXPECT_EQ(segment->candidate(1).value, sample.value);
      }
    }
  }
}

TEST_F(T13nPromotionRewriterTest, ShortNameAfterKatakana) {
  const T13nPromotionRewriter rewriter;
  const auto check = [&](const char* left, bool expected, bool private_mode,
                         bool password, bool known) {
    SCOPED_TRACE(left);
    config::Config config;
    config.set_custom_desktop_katakana_promotion(true);
    config.set_incognito_mode(private_mode);
    commands::Context context;
    context.set_preceding_text(left);
    if (password) context.set_input_field_type(commands::Context::PASSWORD);
    composer::Composer composer;
    composer.SetInputMode(transliteration::HIRAGANA);
    composer.SetPreeditTextForTestOnly("ぜると");
    const auto request = ConversionRequestBuilder()
                             .SetConfig(config)
                             .SetComposer(composer)
                             .SetContext(context)
                             .SetRequestType(ConversionRequest::CONVERSION)
                             .Build();
    Segments segments;
    auto* segment = segments.push_back_segment();
    segment->set_key("ぜると");
    AddCandidateWithValue("ぜると", segment);
    if (known) AddCandidateWithValue("別候補", segment);
    auto* meta = segment->mutable_meta_candidates();
    meta->resize(transliteration::NUM_T13N_TYPES);
    auto& katakana = meta->at(transliteration::FULL_KATAKANA);
    katakana.key = "ぜると";
    katakana.value = "ゼルト";
    ASSERT_EQ(rewriter.Rewrite(request, &segments), expected);
    EXPECT_EQ(segment->candidate(0).value, "ぜると");
    if (expected) {
      ASSERT_EQ(segment->candidates_size(), 2);
      EXPECT_EQ(segment->candidate(1).value, "ゼルト");
      EXPECT_FALSE(rewriter.Rewrite(request, &segments));
    }
  };
  for (const char* left : {"グラン", "名前はグラン・", "アー", "ルーナ・"}) {
    check(left, true, false, false, false);
  }
  for (const char* left : {"", "名前は", "グ・", "グラン。", "グラン\n", "ーー", "ーゼ"}) {
    check(left, false, false, false, false);
  }
  check("グラン・", false, true, false, false);
  check("グラン・", false, false, true, false);
  check("グラン・", false, false, false, true);
}

TEST_F(T13nPromotionRewriterTest, DesktopUsesGeneratedTransliteration) {
  const T13nPromotionRewriter rewriter;
  const ConversionRequest base = CreateDesktopPromotionRequest();
  for (const auto type : {ConversionRequest::CONVERSION,
                          ConversionRequest::PREDICTION,
                          ConversionRequest::SUGGESTION}) {
    SCOPED_TRACE(static_cast<int>(type));
    const ConversionRequest request = ConversionRequestBuilder()
                                          .SetConversionRequest(base)
                                          .SetRequestType(type)
                                          .Build();
    Segments segments;
    Segment* segment = segments.push_back_segment();
    segment->set_key("ぐらんぜる");
    AddCandidateWithValue("ぐらんぜる", segment);
    ASSERT_TRUE(t13n_rewriter_->Rewrite(request, &segments));
    ASSERT_GT(segment->meta_candidates_size(), transliteration::FULL_KATAKANA);
    EXPECT_EQ(segment->meta_candidate(transliteration::FULL_KATAKANA).value,
              "グランゼル");
    ASSERT_TRUE(rewriter.Rewrite(request, &segments));
    ASSERT_EQ(segment->candidates_size(), 2);
    EXPECT_EQ(segment->candidate(0).value, "ぐらんぜる");
    EXPECT_EQ(segment->candidate(1).value, "グランゼル");
    EXPECT_EQ(segment->candidate(1).key, "ぐらんぜる");
    EXPECT_FALSE(rewriter.Rewrite(request, &segments));
  }
}

TEST_F(T13nPromotionRewriterTest, DesktopPromotionOptIn) {
  const T13nPromotionRewriter rewriter;
  Segments segments;
  Segment* segment = MakeDesktopUnknownSegment(&segments);
  const ConversionRequest disabled;
  EXPECT_EQ(rewriter.capability(disabled), RewriterInterface::NOT_AVAILABLE);
  EXPECT_FALSE(rewriter.Rewrite(disabled, &segments));
  const ConversionRequest enabled = CreateDesktopPromotionRequest();
  EXPECT_EQ(rewriter.capability(enabled), RewriterInterface::ALL);
  EXPECT_TRUE(rewriter.Rewrite(enabled, &segments));
  EXPECT_EQ(segment->candidate(0).value, "ぐらんぜる");
  EXPECT_EQ(GetCandidateIndexByValue("グランゼル", *segment), 1);
  EXPECT_FALSE(rewriter.Rewrite(enabled, &segments));
  EXPECT_EQ(segment->candidates_size(), 2);
}

TEST_F(T13nPromotionRewriterTest, DesktopPromotionPreservesKnownCandidate) {
  const T13nPromotionRewriter rewriter;
  Segments segments;
  Segment* segment = MakeDesktopUnknownSegment(&segments);
  AddCandidateWithValue("具覧", segment);
  const ConversionRequest enabled = CreateDesktopPromotionRequest();
  EXPECT_FALSE(rewriter.Rewrite(enabled, &segments));
  EXPECT_EQ(GetCandidateIndexByValue("グランゼル", *segment), -1);
}

TEST_F(T13nPromotionRewriterTest, DesktopPromotionPreservesHistory) {
  const T13nPromotionRewriter rewriter;
  Segments segments;
  Segment* segment = MakeDesktopUnknownSegment(&segments);
  segment->mutable_candidate(0)->attributes =
      converter::Attribute::USER_HISTORY_PREDICTION;
  const ConversionRequest enabled = CreateDesktopPromotionRequest();
  EXPECT_FALSE(rewriter.Rewrite(enabled, &segments));
  EXPECT_EQ(segment->candidates_size(), 1);
}

Segment* MakeDesktopUnknownFragment(Segments* segments, const char* key,
                                    const char* katakana_value) {
  Segment* segment = segments->push_back_segment();
  segment->set_key(key);
  AddCandidateWithValue(key, segment);
  auto* meta = segment->mutable_meta_candidates();
  meta->resize(transliteration::NUM_T13N_TYPES);
  auto& katakana = meta->at(transliteration::FULL_KATAKANA);
  katakana.key = key;
  katakana.content_key = key;
  katakana.value = katakana_value;
  katakana.content_value = katakana_value;
  return segment;
}

// An unknown word split into two fragments gets a joined katakana
// candidate; a known candidate in either fragment blocks it.
TEST_F(T13nPromotionRewriterTest, DesktopPromotionJoinedFragments) {
  const T13nPromotionRewriter rewriter;
  const ConversionRequest enabled = CreateDesktopPromotionRequest();
  Segments segments;
  MakeDesktopUnknownFragment(&segments, "ぐらん", "グラン");
  MakeDesktopUnknownFragment(&segments, "ぜる", "ゼル");
  ASSERT_TRUE(rewriter.Rewrite(enabled, &segments));
  const Segment& first = segments.conversion_segment(0);
  ASSERT_EQ(first.candidates_size(), 2);
  EXPECT_EQ(first.candidate(0).value, "ぐらん");
  EXPECT_EQ(first.candidate(1).value, "グランゼル");
  EXPECT_EQ(first.candidate(1).key, "ぐらんぜる");
  EXPECT_EQ(first.candidate(1).converted_segment_count, 2);
  EXPECT_FALSE(rewriter.Rewrite(enabled, &segments));

  Segments known;
  MakeDesktopUnknownFragment(&known, "ぐらん", "グラン");
  Segment* second = MakeDesktopUnknownFragment(&known, "ぜる", "ゼル");
  AddCandidateWithValue("出る", second);
  EXPECT_FALSE(rewriter.Rewrite(enabled, &known));
  EXPECT_EQ(known.conversion_segment(0).candidates_size(), 1);

  // Three segments are a sentence, not a split word.
  Segments sentence;
  MakeDesktopUnknownFragment(&sentence, "ぐらん", "グラン");
  MakeDesktopUnknownFragment(&sentence, "ぜる", "ゼル");
  MakeDesktopUnknownFragment(&sentence, "です", "デス");
  EXPECT_FALSE(rewriter.Rewrite(enabled, &sentence));
}

// A protected candidate far down the list no longer blocks promotion.
TEST_F(T13nPromotionRewriterTest, DesktopPromotionIgnoresDeepProtected) {
  const T13nPromotionRewriter rewriter;
  Segments segments;
  Segment* segment = MakeDesktopUnknownSegment(&segments);
  AddCandidateWithValue("ぐらんぜる", segment);
  AddCandidateWithValue("ぐらんぜる", segment);
  AddCandidateWithValue("ぐらんぜる", segment);
  segment->mutable_candidate(3)->attributes =
      converter::Attribute::USER_DICTIONARY;
  const ConversionRequest enabled = CreateDesktopPromotionRequest();
  ASSERT_TRUE(rewriter.Rewrite(enabled, &segments));
  EXPECT_EQ(GetCandidateIndexByValue("グランゼル", *segment), 1);
}

TEST_F(T13nPromotionRewriterTest, DesktopPromotionMovesExistingCandidate) {
  const T13nPromotionRewriter rewriter;
  Segments segments;
  Segment* segment = MakeDesktopUnknownSegment(&segments);
  // Literal candidate variants in the first three slots are permitted.
  AddCandidateWithValue("ぐらんぜる", segment);
  AddCandidateWithValue("ぐらんぜる", segment);
  AddCandidateWithValue("グランゼル", segment);
  segment->mutable_candidate(3)->lid = 42;
  const ConversionRequest enabled = CreateDesktopPromotionRequest();
  EXPECT_TRUE(rewriter.Rewrite(enabled, &segments));
  EXPECT_EQ(GetCandidateIndexByValue("グランゼル", *segment), 1);
  EXPECT_EQ(segment->candidate(1).lid, 42);
  EXPECT_EQ(segment->candidates_size(), 4);
}

TEST_F(T13nPromotionRewriterTest, DesktopSkipsPartialCandidate) {
  Segments segments;
  Segment* segment = MakeDesktopUnknownSegment(&segments);
  segment->mutable_candidate(0)->attributes =
      converter::Attribute::PARTIALLY_KEY_CONSUMED;
  segment->mutable_candidate(0)->consumed_key_size = 2;
  const T13nPromotionRewriter rewriter;
  EXPECT_FALSE(rewriter.Rewrite(CreateDesktopPromotionRequest(), &segments));
  EXPECT_EQ(segment->candidates_size(), 1);
}

TEST_F(T13nPromotionRewriterTest, DesktopRespectsDisabledTransliteration) {
  Segments segments;
  Segment* segment = MakeDesktopUnknownSegment(&segments);
  config::Config config;
  config.set_custom_desktop_katakana_promotion(true);
  config.set_use_t13n_conversion(false);
  const ConversionRequest request =
      ConversionRequestBuilder()
          .SetConversionRequest(CreateDesktopPromotionRequest())
          .SetConfig(config)
          .Build();
  const T13nPromotionRewriter rewriter;
  EXPECT_FALSE(rewriter.Rewrite(request, &segments));
  EXPECT_EQ(segment->candidates_size(), 1);
}

TEST_F(T13nPromotionRewriterTest, Capability) {
  T13nPromotionRewriter rewriter;

  // Mobile
  const ConversionRequest mobile_conv_request = CreateMobileConversionRequest();
  EXPECT_EQ(rewriter.capability(mobile_conv_request), RewriterInterface::ALL);

  // Desktop
  ConversionRequest default_conv_request;
  EXPECT_EQ(rewriter.capability(default_conv_request),
            RewriterInterface::NOT_AVAILABLE);
}

TEST_F(T13nPromotionRewriterTest, PromoteKatakanaFromT13N) {
  T13nPromotionRewriter rewriter;

  Segments segments;
  composer_.SetInputMode(transliteration::HIRAGANA);
  composer_.SetPreeditTextForTestOnly("きょう");
  Segment* segment = segments.push_back_segment();
  segment->set_key("きょう");
  AddCandidateWithValue("今日", segment);
  AddCandidateWithValue("きょう", segment);
  AddCandidateWithValue("強", segment);
  AddCandidateWithValue("教", segment);
  AddCandidateWithValue("凶", segment);
  AddCandidateWithValue("卿", segment);

  EXPECT_EQ(GetCandidateIndexByValue("キョウ", *segment), -1);

  const ConversionRequest mobile_conv_request = CreateMobileConversionRequest();
  EXPECT_TRUE(t13n_rewriter_->Rewrite(mobile_conv_request, &segments));
  EXPECT_EQ(GetCandidateIndexByValue("キョウ", *segment), -1);

  EXPECT_TRUE(rewriter.Rewrite(mobile_conv_request, &segments));
  EXPECT_EQ(GetCandidateIndexByValue("キョウ", *segment), 5);
}

TEST_F(T13nPromotionRewriterTest, PromoteKatakanaFromT13NForFewCandidates) {
  T13nPromotionRewriter rewriter;

  Segments segments;
  composer_.SetInputMode(transliteration::HIRAGANA);
  composer_.SetPreeditTextForTestOnly("きょう");
  Segment* segment = segments.push_back_segment();
  segment->set_key("きょう");
  AddCandidateWithValue("今日", segment);
  AddCandidateWithValue("きょう", segment);
  AddCandidateWithValue("強", segment);

  EXPECT_EQ(GetCandidateIndexByValue("キョウ", *segment), -1);

  const ConversionRequest mobile_conv_request = CreateMobileConversionRequest();
  EXPECT_TRUE(t13n_rewriter_->Rewrite(mobile_conv_request, &segments));
  EXPECT_EQ(GetCandidateIndexByValue("キョウ", *segment), -1);

  EXPECT_TRUE(rewriter.Rewrite(mobile_conv_request, &segments));
  EXPECT_EQ(GetCandidateIndexByValue("キョウ", *segment), 3);
}

TEST_F(T13nPromotionRewriterTest, PromoteKatakana) {
  T13nPromotionRewriter rewriter;

  Segments segments;
  composer_.SetInputMode(transliteration::HIRAGANA);
  composer_.SetPreeditTextForTestOnly("きょう");
  Segment* segment = segments.push_back_segment();
  segment->set_key("きょう");
  AddCandidateWithValue("今日", segment);
  AddCandidateWithValue("きょう", segment);
  AddCandidateWithValue("強", segment);
  AddCandidateWithValue("教", segment);
  AddCandidateWithValue("凶", segment);
  AddCandidateWithValue("卿", segment);
  AddCandidateWithValue("京", segment);
  AddCandidateWithValue("キョウ", segment);

  const int katakana_index = GetCandidateIndexByValue("キョウ", *segment);
  EXPECT_EQ(katakana_index, 7);

  converter::Candidate* katakana_candidate =
      segment->mutable_candidate(katakana_index);
  katakana_candidate->lid = 1;
  katakana_candidate->rid = 1;

  const ConversionRequest mobile_conv_request = CreateMobileConversionRequest();
  EXPECT_TRUE(t13n_rewriter_->Rewrite(mobile_conv_request, &segments));

  EXPECT_TRUE(rewriter.Rewrite(mobile_conv_request, &segments));

  const int promoted_index = GetCandidateIndexByValue("キョウ", *segment);
  // Make sure that the existing candidate was promoted.
  EXPECT_EQ(promoted_index, 5);
  EXPECT_EQ(segment->candidate(promoted_index).lid, 1);
  EXPECT_EQ(segment->candidate(promoted_index).rid, 1);
}

TEST_F(T13nPromotionRewriterTest, PromoteKatakanaOffset) {
  T13nPromotionRewriter rewriter;

  Segments segments;
  composer_.SetInputMode(transliteration::HIRAGANA);
  composer_.SetPreeditTextForTestOnly("きょう");
  Segment* segment = segments.push_back_segment();
  segment->set_key("きょう");
  AddCandidateWithValue("今日", segment);
  AddCandidateWithValue("きょう", segment);
  AddCandidateWithValue("強", segment);
  AddCandidateWithValue("教", segment);
  AddCandidateWithValue("凶", segment);
  AddCandidateWithValue("卿", segment);
  AddCandidateWithValue("京", segment);
  AddCandidateWithValue("キョウ", segment);

  const int katakana_index = GetCandidateIndexByValue("キョウ", *segment);
  EXPECT_EQ(katakana_index, 7);

  const ConversionRequest mobile_conv_request = CreateMobileConversionRequest();
  EXPECT_TRUE(t13n_rewriter_->Rewrite(mobile_conv_request, &segments));

  {
    mobile_request_.mutable_decoder_experiment_params()
        ->set_katakana_promotion_offset(-1);
    // Not promoted
    const ConversionRequest conv_request = CreateMobileConversionRequest();
    EXPECT_FALSE(rewriter.Rewrite(conv_request, &segments));
  }
  {
    mobile_request_.mutable_decoder_experiment_params()
        ->set_katakana_promotion_offset(6);
    const ConversionRequest conv_request = CreateMobileConversionRequest();
    EXPECT_TRUE(rewriter.Rewrite(conv_request, &segments));
    const int promoted_index = GetCandidateIndexByValue("キョウ", *segment);
    EXPECT_EQ(promoted_index, 6);
  }
  {
    mobile_request_.mutable_decoder_experiment_params()
        ->set_katakana_promotion_offset(1);
    const ConversionRequest conv_request = CreateMobileConversionRequest();
    EXPECT_TRUE(rewriter.Rewrite(conv_request, &segments));
    const int promoted_index = GetCandidateIndexByValue("キョウ", *segment);
    EXPECT_EQ(promoted_index, 1);
  }
  {
    mobile_request_.mutable_decoder_experiment_params()
        ->set_katakana_promotion_offset(0);
    const ConversionRequest conv_request = CreateMobileConversionRequest();
    EXPECT_TRUE(rewriter.Rewrite(conv_request, &segments));
    const int promoted_index = GetCandidateIndexByValue("キョウ", *segment);
    EXPECT_EQ(promoted_index, 0);
  }
}

TEST_F(T13nPromotionRewriterTest, KatakanaIsAlreadyRankedHigh) {
  T13nPromotionRewriter rewriter;

  Segments segments;
  composer_.SetInputMode(transliteration::HIRAGANA);
  composer_.SetPreeditTextForTestOnly("きょう");
  Segment* segment = segments.push_back_segment();
  segment->set_key("きょう");
  AddCandidateWithValue("今日", segment);
  AddCandidateWithValue("きょう", segment);
  AddCandidateWithValue("キョウ", segment);
  AddCandidateWithValue("強", segment);
  AddCandidateWithValue("教", segment);
  AddCandidateWithValue("凶", segment);
  AddCandidateWithValue("卿", segment);

  EXPECT_EQ(GetCandidateIndexByValue("キョウ", *segment), 2);

  const ConversionRequest mobile_conv_request = CreateMobileConversionRequest();
  EXPECT_TRUE(t13n_rewriter_->Rewrite(mobile_conv_request, &segments));

  EXPECT_FALSE(rewriter.Rewrite(mobile_conv_request, &segments));
  EXPECT_EQ(GetCandidateIndexByValue("キョウ", *segment), 2);
}

TEST_F(T13nPromotionRewriterTest, PromoteKatakanaForMultiSegments) {
  T13nPromotionRewriter rewriter;

  Segments segments;
  composer_.SetInputMode(transliteration::HIRAGANA);
  composer_.SetPreeditTextForTestOnly("きょうははれ");
  Segment* segment = segments.push_back_segment();
  segment->set_key("きょうは");
  AddCandidateWithValue("今日は", segment);
  AddCandidateWithValue("きょうは", segment);
  AddCandidateWithValue("強は", segment);
  AddCandidateWithValue("教は", segment);
  AddCandidateWithValue("凶は", segment);
  AddCandidateWithValue("卿は", segment);

  segment = segments.push_back_segment();
  segment->set_key("はれ");
  AddCandidateWithValue("晴れ", segment);
  AddCandidateWithValue("腫れ", segment);
  AddCandidateWithValue("晴", segment);
  AddCandidateWithValue("貼れ", segment);
  AddCandidateWithValue("張れ", segment);
  AddCandidateWithValue("脹れ", segment);

  const ConversionRequest mobile_conv_request = CreateMobileConversionRequest();
  EXPECT_TRUE(t13n_rewriter_->Rewrite(mobile_conv_request, &segments));

  EXPECT_EQ(
      GetCandidateIndexByValue("キョウハ", segments.conversion_segment(0)), -1);
  EXPECT_EQ(GetCandidateIndexByValue("ハレ", segments.conversion_segment(1)),
            -1);

  EXPECT_TRUE(rewriter.Rewrite(mobile_conv_request, &segments));
  EXPECT_EQ(
      GetCandidateIndexByValue("キョウハ", segments.conversion_segment(0)), 5);
  EXPECT_EQ(GetCandidateIndexByValue("ハレ", segments.conversion_segment(1)),
            5);
}

TEST_F(T13nPromotionRewriterTest, PromoteLatinT13n) {
  T13nPromotionRewriter rewriter;

  Segments segments;
  Segment* segment = segments.push_back_segment();
  segment->set_key("go");
  composer_.SetInputMode(transliteration::HALF_ASCII);
  composer_.SetPreeditTextForTestOnly("go");
  AddCandidateWithValue("google", segment);
  AddCandidateWithValue("golden", segment);
  AddCandidateWithValue("goodness", segment);
  AddCandidateWithValue("governor", segment);
  AddCandidateWithValue("goalkeeper", segment);
  AddCandidateWithValue("gorgeous", segment);

  const ConversionRequest mobile_conv_request = CreateMobileConversionRequest();
  EXPECT_TRUE(t13n_rewriter_->Rewrite(mobile_conv_request, &segments));

  EXPECT_EQ(GetCandidateIndexByValue("go", segments.conversion_segment(0)), -1);

  EXPECT_TRUE(rewriter.Rewrite(mobile_conv_request, &segments));
  EXPECT_LE(GetCandidateIndexByValue("go", segments.conversion_segment(0)), 3);
  EXPECT_LE(GetCandidateIndexByValue("GO", segments.conversion_segment(0)), 4);
  EXPECT_LE(GetCandidateIndexByValue("Go", segments.conversion_segment(0)), 5);
  EXPECT_LE(GetCandidateIndexByValue("ｇｏ", segments.conversion_segment(0)),
            6);
  EXPECT_LE(GetCandidateIndexByValue("ＧＯ", segments.conversion_segment(0)),
            7);
  EXPECT_LE(GetCandidateIndexByValue("Ｇｏ", segments.conversion_segment(0)),
            8);
}

TEST_F(T13nPromotionRewriterTest, PromoteLatinT13nSkipExisting) {
  T13nPromotionRewriter rewriter;

  Segments segments;
  Segment* segment = segments.push_back_segment();
  segment->set_key("go");
  composer_.SetInputMode(transliteration::HALF_ASCII);
  composer_.SetPreeditTextForTestOnly("go");
  AddCandidateWithValue("go", segment);
  AddCandidateWithValue("ｇｏ", segment);
  AddCandidateWithValue("google", segment);
  AddCandidateWithValue("golden", segment);
  AddCandidateWithValue("goodness", segment);
  AddCandidateWithValue("governor", segment);
  AddCandidateWithValue("goalkeeper", segment);
  AddCandidateWithValue("gorgeous", segment);

  const ConversionRequest mobile_conv_request = CreateMobileConversionRequest();
  EXPECT_TRUE(t13n_rewriter_->Rewrite(mobile_conv_request, &segments));
  EXPECT_TRUE(rewriter.Rewrite(mobile_conv_request, &segments));
  EXPECT_EQ(segments.conversion_segment(0).candidate(1).value, "ｇｏ");
  for (size_t i = 2; i < segments.conversion_segment(0).candidates_size();
       ++i) {
    // No dup T13N candidates
    EXPECT_NE(segments.conversion_segment(0).candidate(i).value, "ｇｏ");
  }
}

TEST_F(T13nPromotionRewriterTest, PromoteNumberT13n) {
  T13nPromotionRewriter rewriter;

  Segments segments;
  Segment* segment = segments.push_back_segment();
  segment->set_key("12");
  composer_.SetInputMode(transliteration::HALF_ASCII);
  composer_.SetPreeditTextForTestOnly("12");
  AddCandidateWithValue("12日", segment);
  AddCandidateWithValue("12月", segment);
  AddCandidateWithValue("1/2", segment);
  AddCandidateWithValue("12個", segment);

  const ConversionRequest mobile_conv_request = CreateMobileConversionRequest();
  EXPECT_TRUE(t13n_rewriter_->Rewrite(mobile_conv_request, &segments));

  EXPECT_EQ(GetCandidateIndexByValue("１２", segments.conversion_segment(0)),
            -1);

  EXPECT_TRUE(rewriter.Rewrite(mobile_conv_request, &segments));
  EXPECT_LE(GetCandidateIndexByValue("１２", segments.conversion_segment(0)),
            4);
}

}  // namespace
}  // namespace mozc

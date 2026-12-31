#include "rewriter/romaji_typo_rewriter.h"

#include <memory>
#include <string>

#include "absl/strings/string_view.h"
#include "composer/composer.h"
#include "composer/table.h"
#include "converter/attribute.h"
#include "converter/segments.h"
#include "dictionary/dictionary_interface.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "request/conversion_request.h"
#include "testing/gunit.h"
#include "transliteration/transliteration.h"

namespace mozc::experimental {
namespace {
class TestDictionary final : public dictionary::DictionaryInterface {
 public:
  bool recognize_original = false;
  using dictionary::DictionaryInterface::LookupExact;
  void LookupExact(absl::string_view key, Callback* cb) const override {
    if (recognize_original && key == "うちまちがお") {
      cb->OnToken(key, key, dictionary::Token(key, key));
    }
    if (key == "うちまちがい") {
      cb->OnToken(key, key, dictionary::Token(key, "打ち間違い"));
    }
  }
};

// The default Composer has an empty table. Load the desktop romaji rules
// before sending keys so both the preedit and raw input match a real session.
void ConfigureRomaji(composer::Composer& composer) {
  auto table = std::make_shared<composer::Table>();
  ASSERT_TRUE(table->InitializeWithRequestAndConfig(commands::Request(),
                                                    config::Config()));
  composer.SetTable(table);
  composer.SetInputMode(transliteration::HIRAGANA);
}

TEST(RomajiTypoRewriterTest, PreserveKnownLiteralBeforeLookingForEdits) {
  TestDictionary dict;
  RomajiTypoRewriter rewriter(dict);
  composer::Composer composer;
  ASSERT_NO_FATAL_FAILURE(ConfigureRomaji(composer));
  for (char c : std::string("uchimachigao"))
    composer.InsertCharacter(std::string(1, c));
  config::Config config;
  config.set_custom_romaji_typos(true);
  const auto request = ConversionRequestBuilder()
                           .SetComposer(composer)
                           .SetConfig(config)
                           .SetRequestType(ConversionRequest::CONVERSION)
                           .Build();
  ASSERT_EQ(request.key(), "うちまちがお");
  Segments segments;
  auto* segment = segments.push_back_segment();
  segment->set_key(request.key());
  auto* literal = segment->add_candidate();
  literal->key = std::string(request.key());
  literal->value = literal->key;
  dict.recognize_original = true;
  EXPECT_FALSE(rewriter.Rewrite(request, &segments));
  ASSERT_EQ(segment->candidates_size(), 1);
  dict.recognize_original = false;
  ASSERT_TRUE(rewriter.Rewrite(request, &segments));
  EXPECT_EQ(segment->candidate(0).value, "うちまちがお");
  EXPECT_EQ(segment->candidate(1).value, "打ち間違い");
}

TEST(RomajiTypoRewriterTest, ExplicitConversionOnly) {
  TestDictionary dict;
  RomajiTypoRewriter rewriter(dict);
  composer::Composer composer;
  ASSERT_NO_FATAL_FAILURE(ConfigureRomaji(composer));
  for (char c : std::string("uchiamchigai"))
    composer.InsertCharacter(std::string(1, c));
  config::Config config;
  auto build = [&] {
    return ConversionRequestBuilder()
        .SetComposer(composer)
        .SetConfig(config)
        .SetRequestType(ConversionRequest::CONVERSION)
        .Build();
  };
  const auto disabled = build();
  Segments segments;
  auto* segment = segments.push_back_segment();
  segment->set_key(disabled.key());
  auto* first = segment->add_candidate();
  first->key = std::string(disabled.key());
  first->value = first->key;
  EXPECT_FALSE(rewriter.Rewrite(disabled, &segments));
  config.set_custom_romaji_typos(true);
  config.set_incognito_mode(true);
  EXPECT_FALSE(rewriter.Rewrite(build(), &segments));
  config.set_incognito_mode(false);
  ASSERT_TRUE(rewriter.Rewrite(build(), &segments));
  ASSERT_EQ(segment->candidates_size(), 2);
  EXPECT_EQ(segment->candidate(0).value, disabled.key());
  EXPECT_EQ(segment->candidate(1).value, "打ち間違い");
  EXPECT_EQ(segment->candidate(1).key, disabled.key());
  EXPECT_TRUE(segment->candidate(1).attributes &
              converter::Attribute::TYPING_CORRECTION);
  EXPECT_FALSE(rewriter.Rewrite(build(), &segments));
}
TEST(RomajiTypoRewriterTest, SuggestionWithLiteralTop) {
  TestDictionary dict;
  RomajiTypoRewriter rewriter(dict);
  composer::Composer composer;
  ASSERT_NO_FATAL_FAILURE(ConfigureRomaji(composer));
  for (char c : std::string("uchiamchigai"))
    composer.InsertCharacter(std::string(1, c));
  config::Config config;
  config.set_custom_romaji_typos(true);
  for (const auto type : {ConversionRequest::SUGGESTION,
                          ConversionRequest::PREDICTION}) {
    const auto request = ConversionRequestBuilder()
                             .SetComposer(composer)
                             .SetConfig(config)
                             .SetRequestType(type)
                             .Build();
    ASSERT_EQ(request.key(), composer.GetQueryForConversion());
    Segments segments;
    auto* segment = segments.push_back_segment();
    segment->set_key(request.key());
    auto* literal = segment->add_candidate();
    literal->key = std::string(request.key());
    literal->value = literal->key;
    ASSERT_TRUE(rewriter.Rewrite(request, &segments));
    ASSERT_EQ(segment->candidates_size(), 2);
    EXPECT_EQ(segment->candidate(1).value, "打ち間違い");
    EXPECT_TRUE(segment->candidate(1).attributes &
                converter::Attribute::NO_LEARNING);
    EXPECT_EQ(segment->candidate(0).value, request.key());
    EXPECT_EQ(segment->candidate(1).key, request.key());

    // Even a mixed preedit is not repaired if it has multiple segments.
    const std::string reading(request.key());
    ASSERT_GT(reading.size(), 6);
    Segments split;
    for (const auto& key : {reading.substr(0, 6), reading.substr(6)}) {
      auto* part = split.push_back_segment();
      part->set_key(key);
      auto* candidate = part->add_candidate();
      candidate->key = key;
      candidate->value = key;
    }
    EXPECT_FALSE(rewriter.Rewrite(request, &split));
    EXPECT_EQ(split.conversion_segment(0).candidates_size(), 1);

    // The complete raw input must not be used to repair only a prefix.
    const std::string prefix = reading.substr(0, 6);
    const auto shortened = ConversionRequestBuilder()
                               .SetComposer(composer)
                               .SetConfig(config)
                               .SetRequestType(type)
                               .SetKey(prefix)
                               .Build();
    Segments partial;
    auto* part = partial.push_back_segment();
    part->set_key(prefix);
    auto* candidate = part->add_candidate();
    candidate->key = prefix;
    candidate->value = prefix;
    EXPECT_FALSE(rewriter.Rewrite(shortened, &partial));
    EXPECT_EQ(part->candidates_size(), 1);
  }
  // A predicted completion on top never triggers a correction.
  const auto request = ConversionRequestBuilder()
                           .SetComposer(composer)
                           .SetConfig(config)
                           .SetRequestType(ConversionRequest::SUGGESTION)
                           .Build();
  Segments segments;
  auto* segment = segments.push_back_segment();
  segment->set_key(request.key());
  auto* predicted = segment->add_candidate();
  predicted->key = std::string(request.key());
  predicted->value = "打ち間違いを";
  EXPECT_FALSE(rewriter.Rewrite(request, &segments));
  EXPECT_EQ(segment->candidates_size(), 1);
}

TEST(RomajiTypoRewriterTest, SuggestionPreservesPureLatinInput) {
  TestDictionary dict;
  RomajiTypoRewriter rewriter(dict);
  composer::Composer composer;
  ASSERT_NO_FATAL_FAILURE(ConfigureRomaji(composer));
  composer.SetInputMode(transliteration::HALF_ASCII);
  for (char c : std::string("uchiamchigai"))
    composer.InsertCharacter(std::string(1, c));
  config::Config config;
  config.set_custom_romaji_typos(true);
  const auto request = ConversionRequestBuilder()
                           .SetComposer(composer)
                           .SetConfig(config)
                           .SetRequestType(ConversionRequest::SUGGESTION)
                           .Build();
  ASSERT_EQ(request.key(), "uchiamchigai");
  Segments segments;
  auto* segment = segments.push_back_segment();
  segment->set_key(request.key());
  auto* literal = segment->add_candidate();
  literal->key = std::string(request.key());
  literal->value = literal->key;
  EXPECT_FALSE(rewriter.Rewrite(request, &segments));
  EXPECT_EQ(segment->candidates_size(), 1);
}

TEST(RomajiTypoRewriterTest, MultipleAdjacentKeysAcrossSegments) {
  TestDictionary dict;
  RomajiTypoRewriter rewriter(dict);
  composer::Composer composer;
  ASSERT_NO_FATAL_FAILURE(ConfigureRomaji(composer));
  for (char key : std::string("utomstigao"))
    composer.InsertCharacter(std::string(1, key));
  config::Config config;
  config.set_custom_romaji_typos(true);
  const auto request = ConversionRequestBuilder()
                           .SetComposer(composer)
                           .SetConfig(config)
                           .SetRequestType(ConversionRequest::CONVERSION)
                           .Build();
  const std::string reading(request.key());
  ASSERT_EQ(reading.substr(0, 6), "うと");
  Segments segments;
  for (const auto& key : {reading.substr(0, 6), reading.substr(6)}) {
    auto* part = segments.push_back_segment();
    part->set_key(key);
    auto* literal = part->add_candidate();
    literal->key = key;
    literal->value = key;
  }
  auto* second = segments.mutable_conversion_segment(1);
  second->set_segment_type(Segment::FIXED_BOUNDARY);
  EXPECT_FALSE(rewriter.Rewrite(request, &segments));
  second->set_segment_type(Segment::FREE);
  second->mutable_candidate(0)->attributes = converter::Attribute::USER_DICTIONARY;
  EXPECT_FALSE(rewriter.Rewrite(request, &segments));
  second->mutable_candidate(0)->attributes = 0;
  ASSERT_TRUE(rewriter.Rewrite(request, &segments));
  const auto& first = segments.conversion_segment(0);
  ASSERT_EQ(first.candidates_size(), 2);
  EXPECT_EQ(first.candidate(0).value, "うと");
  EXPECT_EQ(first.candidate(1).value, "打ち間違い");
  EXPECT_EQ(first.candidate(1).converted_segment_count, 2);
  EXPECT_EQ(first.candidate(1).key, reading);
  EXPECT_FALSE(rewriter.Rewrite(request, &segments));
}

}  // namespace
}  // namespace mozc::experimental

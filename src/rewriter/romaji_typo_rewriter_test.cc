#include "rewriter/romaji_typo_rewriter.h"

#include <string>

#include "absl/strings/string_view.h"
#include "composer/composer.h"
#include "converter/attribute.h"
#include "converter/segments.h"
#include "dictionary/dictionary_interface.h"
#include "protocol/config.pb.h"
#include "request/conversion_request.h"
#include "testing/gunit.h"

namespace mozc::experimental {
namespace {
class TestDictionary final : public dictionary::DictionaryInterface {
 public:
  using dictionary::DictionaryInterface::LookupExact;
  void LookupExact(absl::string_view key, Callback* cb) const override {
    if (key == "うちまちがい") {
      cb->OnToken(key, key, dictionary::Token(key, "打ち間違い"));
    }
  }
};

TEST(RomajiTypoRewriterTest, ExplicitConversionOnly) {
  TestDictionary dict;
  RomajiTypoRewriter rewriter(dict);
  composer::Composer composer;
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
}  // namespace
}  // namespace mozc::experimental

#include "rewriter/prediction_diversity_rewriter.h"

#include "converter/attribute.h"
#include "converter/segments.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "request/conversion_request.h"
#include "testing/gunit.h"

namespace mozc::experimental {
namespace {
TEST(PredictionDiversityTest, PreserveExactAndProtectedCandidates) {
  PredictionDiversityRewriter rewriter;
  Segments segments;
  auto* s = segments.push_back_segment();
  s->set_key("こうせい");
  const auto add = [&](const char* key, const char* value) {
    auto* c = s->add_candidate();
    c->key = key;
    c->value = value;
  };
  add("こうせい", "構成");
  add("こうせいする", "構成する");
  add("こうせいした", "構成した");
  add("こうせい", "公正");
  config::Config config;
  config.set_suggestions_size(3);
  commands::Context context;
  const auto request = [&](auto type) {
    return ConversionRequestBuilder().SetConfig(config).SetContext(context)
        .SetKey("こうせい").SetRequestType(type).Build();
  };
  const auto suggest = [&]() {
    return rewriter.Rewrite(request(ConversionRequest::SUGGESTION), &segments);
  };
  EXPECT_FALSE(suggest());
  config.set_custom_prediction_diversity(true);
  EXPECT_FALSE(rewriter.Rewrite(request(ConversionRequest::CONVERSION), &segments));
  config.set_incognito_mode(true);
  EXPECT_FALSE(suggest());
  config.set_incognito_mode(false);
  context.set_input_field_type(commands::Context::PASSWORD);
  EXPECT_FALSE(suggest());
  context.set_input_field_type(commands::Context::NORMAL);
  s->mutable_candidate(2)->attributes = converter::Attribute::USER_DICTIONARY;
  EXPECT_FALSE(suggest());
  s->mutable_candidate(2)->attributes = 0;
  s->mutable_candidate(3)->attributes = converter::Attribute::USER_HISTORY_PREDICTION;
  EXPECT_FALSE(suggest());
  s->mutable_candidate(3)->attributes = 0;
  ASSERT_TRUE(suggest());
  EXPECT_FALSE(suggest());
  ASSERT_EQ(s->candidates_size(), 4);
  EXPECT_EQ(s->candidate(0).value, "構成");
  EXPECT_EQ(s->candidate(1).value, "構成する");
  EXPECT_EQ(s->candidate(2).value, "公正");
  EXPECT_EQ(s->candidate(3).value, "構成した");
}
}  // namespace
}  // namespace mozc::experimental

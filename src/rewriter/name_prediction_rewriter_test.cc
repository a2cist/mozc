#include "rewriter/name_prediction_rewriter.h"

#include "converter/segments.h"
#include "protocol/config.pb.h"
#include "request/conversion_request.h"
#include "testing/gunit.h"

namespace mozc::experimental {
namespace {
TEST(NamePredictionTest, EmptyHistoryAndNoOtherResults) {
  NamePredictionRewriter rewriter;
  config::Config config;
  auto request = [&] {
    return ConversionRequestBuilder()
        .SetConfig(config)
        .SetRequestType(ConversionRequest::SUGGESTION)
        .SetKey("まだらめば")
        .Build();
  };
  Segments segments;
  auto* segment = segments.push_back_segment();
  segment->set_key("まだらめば");
  EXPECT_FALSE(rewriter.Rewrite(request(), &segments));
  config.set_custom_name_prediction(true);
  config.set_incognito_mode(true);
  EXPECT_FALSE(rewriter.Rewrite(request(), &segments));
  config.set_incognito_mode(false);
  ASSERT_TRUE(rewriter.Rewrite(request(), &segments));
  EXPECT_FALSE(rewriter.Rewrite(request(), &segments));
  ASSERT_EQ(segment->candidates_size(), 1);
  EXPECT_EQ(segment->candidate(0).key, "まだらめばく");
  EXPECT_EQ(segment->candidate(0).value, "斑目貘");
}
TEST(NamePredictionTest, SharedReadingSkipsExistingValue) {
  NamePredictionRewriter rewriter;
  config::Config config;
  config.set_custom_name_prediction(true);
  const auto request = ConversionRequestBuilder()
      .SetConfig(config)
      .SetRequestType(ConversionRequest::SUGGESTION)
      .SetKey("ぜんいんま")
      .Build();
  Segments segments;
  auto* segment = segments.push_back_segment();
  segment->set_key("ぜんいんま");
  segment->add_candidate()->value = "禪院真依";
  ASSERT_TRUE(rewriter.Rewrite(request, &segments));
  ASSERT_EQ(segment->candidates_size(), 2);
  EXPECT_EQ(segment->candidate(1).value, "禪院真希");
  EXPECT_FALSE(rewriter.Rewrite(request, &segments));
}
}  // namespace
}  // namespace mozc::experimental

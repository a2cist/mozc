#include "rewriter/compound_history_rewriter.h"

#include <cstdint>

#include "base/config_file_stream.h"
#include "testing/mozctest.h"
#include "converter/attribute.h"
#include "converter/segments.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "request/conversion_request.h"
#include "testing/gunit.h"

namespace mozc::experimental {
namespace {

ConversionRequest RequestForTest(bool enabled, bool password = false) {
  config::Config config;
  config.set_custom_compound_history(enabled);
  commands::Context context;
  if (password) context.set_input_field_type(commands::Context::PASSWORD);
  return ConversionRequestBuilder()
      .SetConfig(config)
      .SetContext(context)
      .SetRequestType(ConversionRequest::CONVERSION)
      .Build();
}

void Fill(Segments* segments, uint64_t id, bool kana) {
  auto* a = segments->push_back_segment();
  auto* b = segments->push_back_segment();
  a->set_key("じゆう");
  b->set_key("か");
  auto* stem = a->add_candidate();
  stem->key = "じゆう";
  stem->value = "自由";
  for (int i = 0; i < 2; ++i) {
    auto* c = b->add_candidate();
    c->key = "か";
    c->value = (kana == (i == 0)) ? "か" : "化";
    c->rid = (c->value == "化") ? 12 : 13;
  }
  if (id != 0) {
    a->set_segment_type(Segment::FIXED_VALUE);
    b->set_segment_type(Segment::FIXED_VALUE);
    segments->set_revert_id(id);
  }
}

class CompoundStorageTest : public testing::TestWithTempUserProfile {};

TEST_F(CompoundStorageTest, SaveRestoreAndClear) {
  const auto path = ConfigFileStream::GetFileName("user://compound_test.db");
  const auto request = RequestForTest(true);
  Segments kanji, kana, query;
  Fill(&kanji, 1, false);
  Fill(&kana, 2, true);
  Fill(&query, 0, false);
  {
    CompoundHistoryRewriter writer(path);
    writer.Finish(request, kanji);
    writer.Finish(request, kana);
    ASSERT_TRUE(writer.Sync());
  }
  {
    CompoundHistoryRewriter reader(path);
    ASSERT_TRUE(reader.Rewrite(request, &query));
    reader.Clear();
  }
  Segments fresh;
  Fill(&fresh, 0, false);
  CompoundHistoryRewriter cleared(path);
  EXPECT_FALSE(cleared.Rewrite(request, &fresh));
}

TEST(CompoundHistoryRewriterTest, ConfirmBothThenOfferWholePair) {
  CompoundHistoryRewriter rewriter;
  const auto request = RequestForTest(true);
  Segments kanji, kana, query;
  Fill(&kanji, 1, false);
  Fill(&kana, 2, true);
  Fill(&query, 0, false);
  rewriter.Finish(request, kanji);
  EXPECT_FALSE(rewriter.Rewrite(request, &query));
  rewriter.Finish(RequestForTest(true, true), kana);
  EXPECT_FALSE(rewriter.Rewrite(request, &query));
  rewriter.Finish(request, kana);
  EXPECT_FALSE(rewriter.Rewrite(RequestForTest(false), &query));
  EXPECT_FALSE(rewriter.Rewrite(RequestForTest(true, true), &query));
  ASSERT_TRUE(rewriter.Rewrite(request, &query));
  EXPECT_FALSE(rewriter.Rewrite(request, &query));
  const auto& a = query.conversion_segment(0);
  ASSERT_EQ(a.candidates_size(), 3);
  EXPECT_EQ(a.candidate(0).value, "自由");
  EXPECT_EQ(a.candidate(1).value, "自由化");
  EXPECT_EQ(a.candidate(2).value, "自由か");
  EXPECT_EQ(a.candidate(1).rid, 12);
  EXPECT_EQ(a.candidate(2).rid, 13);
  for (int i = 1; i <= 2; ++i) {
    EXPECT_EQ(a.candidate(i).key, "じゆうか");
    EXPECT_EQ(a.candidate(i).converted_segment_count, 2);
  }
  Segments fresh;
  Fill(&fresh, 0, false);
  rewriter.Revert(kana);
  EXPECT_FALSE(rewriter.Rewrite(request, &fresh));
  rewriter.Finish(request, kana);
  rewriter.Clear();
  EXPECT_FALSE(rewriter.Rewrite(request, &fresh));
}

TEST(CompoundHistoryRewriterTest, JoinedReadingPreservesTopAndMetadata) {
  CompoundHistoryRewriter rewriter;
  const auto request = RequestForTest(true);
  Segments kanji, kana, query;
  Fill(&kanji, 1, false);
  Fill(&kana, 2, true);
  auto* segment = query.push_back_segment();
  segment->set_key("じゆうか");
  for (const char* value : {"自由化", "事由か", "自由か"}) {
    auto* c = segment->add_candidate();
    c->key = "じゆうか";
    c->value = value;
  }
  segment->mutable_candidate(2)->rid = 123;
  rewriter.Finish(request, kanji);
  EXPECT_FALSE(rewriter.Rewrite(request, &query));
  rewriter.Finish(request, kana);
  EXPECT_FALSE(rewriter.Rewrite(RequestForTest(false), &query));
  EXPECT_FALSE(rewriter.Rewrite(RequestForTest(true, true), &query));
  segment->set_segment_type(Segment::FIXED_BOUNDARY);
  EXPECT_FALSE(rewriter.Rewrite(request, &query));
  segment->set_segment_type(Segment::FREE);
  segment->mutable_candidate(1)->attributes = converter::Attribute::USER_DICTIONARY;
  EXPECT_FALSE(rewriter.Rewrite(request, &query));
  segment->mutable_candidate(1)->attributes = 0;
  ASSERT_TRUE(rewriter.Rewrite(request, &query));
  EXPECT_FALSE(rewriter.Rewrite(request, &query));
  ASSERT_EQ(segment->candidates_size(), 3);
  EXPECT_EQ(segment->candidate(0).value, "自由化");
  EXPECT_EQ(segment->candidate(1).value, "自由か");
  EXPECT_EQ(segment->candidate(1).rid, 123);
  EXPECT_EQ(segment->candidate(2).value, "事由か");
  segment->mutable_candidate(1)->value = "自由科";
  EXPECT_FALSE(rewriter.Rewrite(request, &query));
  EXPECT_EQ(segment->candidates_size(), 3);
}

TEST(CompoundHistoryRewriterTest, MissingEndingLeavesCandidatesUntouched) {
  CompoundHistoryRewriter rewriter;
  const auto request = RequestForTest(true);
  Segments kanji, kana, query;
  Fill(&kanji, 1, false);
  Fill(&kana, 2, true);
  Fill(&query, 0, false);
  rewriter.Finish(request, kanji);
  rewriter.Finish(request, kana);
  query.mutable_conversion_segment(1)->mutable_candidate(1)->value = "科";
  EXPECT_FALSE(rewriter.Rewrite(request, &query));
  EXPECT_EQ(query.conversion_segment(0).candidates_size(), 1);
}

}  // namespace
}  // namespace mozc::experimental

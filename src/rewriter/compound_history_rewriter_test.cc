#include "rewriter/compound_history_rewriter.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "absl/strings/string_view.h"
#include "data_manager/data_manager.h"
#include "dictionary/dictionary_interface.h"
#include "engine/modules.h"
#include "protocol/user_dictionary_storage.pb.h"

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

class EndingDictionary final : public dictionary::UserDictionaryInterface {
 public:
  using dictionary::DictionaryInterface::LookupExact;
  bool available = true;
  std::string hidden;
  mutable int calls = 0;
  void LookupExact(absl::string_view key, Callback* cb) const override {
    ++calls;
    if (!available || key != "か") return;
    using T = dictionary::Token;
    cb->OnToken(key, key, T(key, "か", 0, 1381, 1381, T::NONE));
    cb->OnToken(key, key, T(key, "か", 0, 325, 325, T::NONE));
    cb->OnToken(key, key, T(key, "か", 0, 1, 1, T::USER_DICTIONARY));
    cb->OnToken(key, key, T(key, "化", 8, 1941, 1941, T::NONE));
  }
  bool IsSuppressedEntry(absl::string_view, absl::string_view value) const override {
    return value == hidden;
  }
  bool HasSuppressedEntries() const override { return !hidden.empty(); }
  void WaitForReloader() override {}
  std::vector<std::string> GetPosList() const override { return {}; }
  bool Load(const user_dictionary::UserDictionaryStorage&) override { return true; }
};

TEST(CompoundHistoryRewriterTest, RecoverMissingJoinedVariant) {
  EndingDictionary dict;
  CompoundHistoryRewriter rewriter("", dict, dict);
  const auto request = RequestForTest(true);
  Segments kanji, kana;
  Fill(&kanji, 1, false);
  Fill(&kana, 2, true);
  rewriter.Finish(request, kanji);
  Segments query;
  auto* segment = query.push_back_segment();
  segment->set_key("じゆうか");
  auto* top = segment->add_candidate();
  top->key = "じゆうか";
  top->value = "自由化";
  top->lid = 1931;
  top->rid = 1941;
  EXPECT_FALSE(rewriter.Rewrite(request, &query));
  rewriter.Finish(request, kana);
  EXPECT_FALSE(rewriter.Rewrite(RequestForTest(true, true), &query));
  dict.hidden = "自由か";
  EXPECT_FALSE(rewriter.Rewrite(request, &query));
  dict.hidden = "か";
  EXPECT_FALSE(rewriter.Rewrite(request, &query));
  EXPECT_EQ(dict.calls, 0);
  dict.hidden.clear();
  dict.available = false;
  EXPECT_FALSE(rewriter.Rewrite(request, &query));
  dict.available = true;
  ASSERT_TRUE(rewriter.Rewrite(request, &query));
  ASSERT_EQ(segment->candidates_size(), 2);
  EXPECT_EQ(segment->candidate(0).value, "自由化");
  const auto& alt = segment->candidate(1);
  EXPECT_EQ(alt.value, "自由か");
  EXPECT_EQ(alt.key, "じゆうか");
  EXPECT_EQ(alt.lid, 1931);
  EXPECT_EQ(alt.rid, 325);
  EXPECT_TRUE(alt.attributes & converter::Attribute::NO_LEARNING);
  EXPECT_FALSE(rewriter.Rewrite(request, &query));
  EXPECT_EQ(dict.calls, 2);

  Segments reverse;
  auto* other = reverse.push_back_segment();
  other->set_key("じゆうか");
  auto* original = other->add_candidate();
  original->key = "じゆうか";
  original->value = "自由か";
  ASSERT_TRUE(rewriter.Rewrite(request, &reverse));
  ASSERT_EQ(other->candidates_size(), 2);
  EXPECT_EQ(other->candidate(1).value, "自由化");
  EXPECT_EQ(other->candidate(1).rid, 1941);
}

TEST(CompoundHistoryRewriterTest, RecoverMissingSplitEnding) {
  EndingDictionary dict;
  CompoundHistoryRewriter rewriter("", dict, dict);
  const auto request = RequestForTest(true);
  Segments kanji, kana, query;
  Fill(&kanji, 1, false);
  Fill(&kana, 2, true);
  Fill(&query, 0, false);
  rewriter.Finish(request, kanji);
  rewriter.Finish(request, kana);
  query.mutable_conversion_segment(1)->mutable_candidate(1)->value = "科";
  dict.hidden = "自由か";
  EXPECT_FALSE(rewriter.Rewrite(request, &query));
  dict.hidden.clear();
  ASSERT_TRUE(rewriter.Rewrite(request, &query));
  const auto& first = query.conversion_segment(0);
  ASSERT_EQ(first.candidates_size(), 3);
  EXPECT_EQ(first.candidate(2).value, "自由か");
  EXPECT_EQ(first.candidate(2).rid, 325);
  EXPECT_EQ(first.candidate(2).converted_segment_count, 2);
}

class CompoundStorageTest : public testing::TestWithTempUserProfile {};

// Real OSS dictionary, synthetic segment boundaries. No per-word rules.
TEST_F(CompoundStorageTest, RecoverDifferentEndingsWithOssDictionary) {
  auto data = DataManager::CreateFromFile(
      testing::GetSourcePath({"data_manager", "oss", "mozc.data"}),
      "\xEFMOZC\x0D\x0A");
  ASSERT_TRUE(data.ok()) << data.status();
  auto modules = engine::Modules::Create(std::move(data).value());
  ASSERT_TRUE(modules.ok()) << modules.status();
  CompoundHistoryRewriter rewriter("", (*modules)->GetDictionary(),
                                  (*modules)->GetUserDictionary());
  const auto request = RequestForTest(true);
  struct Example {
    std::string reading, stem, ending, a, b;
  };
  const Example cases[] = {
      {"じゆう", "自由", "か", "化", "か"},
      {"こうりつ", "効率", "か", "化", "か"},
      {"じどう", "自動", "か", "化", "か"},
      {"ひつよう", "必要", "か", "化", "か"},
      {"せいさく", "制作", "し", "誌", "し"},
      {"かいはつ", "開発", "しゃ", "者", "社"},
      {"けんきゅう", "研究", "しょ", "所", "書"},
  };
  uint64_t id = 0;
  for (const auto& e : cases) {
    SCOPED_TRACE(e.stem);
    const auto learn = [&](const std::string& ending) {
      Segments confirmed;
      for (int i = 0; i < 2; ++i) {
        auto* part = confirmed.push_back_segment();
        part->set_segment_type(Segment::FIXED_VALUE);
        part->set_key(i == 0 ? e.reading : e.ending);
        auto* c = part->add_candidate();
        c->key = i == 0 ? e.reading : e.ending;
        c->value = i == 0 ? e.stem : ending;
      }
      confirmed.set_revert_id(++id);
      rewriter.Finish(request, confirmed);
    };
    const auto check = [&](const std::string& from, const std::string& to,
                           bool active) {
      Segments query;
      auto* segment = query.push_back_segment();
      segment->set_key(e.reading + e.ending);
      auto* first = segment->add_candidate();
      first->key = e.reading + e.ending;
      first->value = e.stem + from;
      ASSERT_EQ(rewriter.Rewrite(request, &query), active);
      EXPECT_EQ(segment->candidate(0).value, e.stem + from);
      ASSERT_EQ(segment->candidates_size(), active ? 2 : 1);
      if (!active) return;
      EXPECT_EQ(segment->candidate(1).value, e.stem + to);
      EXPECT_NE(segment->candidate(1).rid, 0);
      EXPECT_FALSE(rewriter.Rewrite(request, &query));
    };
    learn(e.a);
    check(e.a, e.b, false);
    learn(e.b);
    check(e.a, e.b, true);
    check(e.b, e.a, true);
  }
}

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

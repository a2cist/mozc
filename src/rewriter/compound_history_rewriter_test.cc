#include "rewriter/compound_history_rewriter.h"

#include <cstdint>
#include <fstream>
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

ConversionRequest RequestWithLearningLevel(
    config::Config::HistoryLearningLevel level, bool incognito = false) {
  config::Config config;
  config.set_custom_compound_history(true);
  config.set_history_learning_level(level);
  config.set_incognito_mode(incognito);
  return ConversionRequestBuilder()
      .SetConfig(config)
      .SetRequestType(ConversionRequest::CONVERSION)
      .Build();
}

// A joined (single-segment) fixed commit, as the converter produces
// for 自由化.
void FillJoined(Segments* segments, uint64_t id, const std::string& value) {
  auto* segment = segments->push_back_segment();
  segment->set_segment_type(Segment::FIXED_VALUE);
  segment->set_key("じゆうか");
  auto* candidate = segment->add_candidate();
  candidate->key = "じゆうか";
  candidate->value = value;
  segments->set_revert_id(id);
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
  using dictionary::DictionaryInterface::LookupPrefix;
  bool available = true;
  void LookupPrefix(absl::string_view key, Callback* cb) const override {
    if (!available) return;
    using T = dictionary::Token;
    if (key == "じゆうか") {
      cb->OnToken("じゆう", "じゆう", T("じゆう", "自由", 0, 1931, 1931,
                                        T::NONE));
    }
  }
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

// Joined commits against the real OSS dictionary: both forms of
// 開発者/開発社 and 自由化/自由か are normally single segments, so the
// pair must form through dictionary-validated boundaries.
TEST_F(CompoundStorageTest, JoinedCommitsWithOssDictionary) {
  auto data = DataManager::CreateFromFile(
      testing::GetSourcePath({"data_manager", "oss", "mozc.data"}),
      "\xEFMOZC\x0D\x0A");
  ASSERT_TRUE(data.ok()) << data.status();
  auto modules = engine::Modules::Create(std::move(data).value());
  ASSERT_TRUE(modules.ok()) << modules.status();
  CompoundHistoryRewriter rewriter("", (*modules)->GetDictionary(),
                                  (*modules)->GetUserDictionary());
  const auto request = RequestForTest(true);
  uint64_t id = 0;
  const auto commit_joined = [&](const std::string& reading,
                                 const std::string& value) {
    Segments segments;
    auto* segment = segments.push_back_segment();
    segment->set_segment_type(Segment::FIXED_VALUE);
    segment->set_key(reading);
    auto* candidate = segment->add_candidate();
    candidate->key = reading;
    candidate->value = value;
    segments.set_revert_id(++id);
    rewriter.Finish(request, segments);
  };
  const auto query_top = [&](const std::string& reading,
                             const std::string& top) {
    Segments segments;
    auto* segment = segments.push_back_segment();
    segment->set_key(reading);
    auto* candidate = segment->add_candidate();
    candidate->key = reading;
    candidate->value = top;
    const bool rewritten = rewriter.Rewrite(request, &segments);
    return std::pair<bool, std::string>(
        rewritten, rewritten && segment->candidates_size() > 1
                       ? segment->candidate(1).value
                       : "");
  };
  commit_joined("かいはつしゃ", "開発者");
  EXPECT_FALSE(query_top("かいはつしゃ", "開発者").first);
  commit_joined("かいはつしゃ", "開発社");
  EXPECT_EQ(query_top("かいはつしゃ", "開発者"),
            std::make_pair(true, std::string("開発社")));
  EXPECT_EQ(query_top("かいはつしゃ", "開発社"),
            std::make_pair(true, std::string("開発者")));
  commit_joined("じゆうか", "自由化");
  EXPECT_FALSE(query_top("じゆうか", "自由化").first);
  commit_joined("じゆうか", "自由か");
  EXPECT_EQ(query_top("じゆうか", "自由化"),
            std::make_pair(true, std::string("自由か")));
  // A sentence-like joined commit forms nothing.
  commit_joined("きょうのてんき", "今日の天気");
  commit_joined("きょうのてんき", "今日の天気");
  EXPECT_FALSE(query_top("きょうのてんき", "今日の天気").first);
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

TEST_F(CompoundStorageTest, RestartKeepsFrequencyOrder) {
  const auto path = ConfigFileStream::GetFileName("user://compound_test.db");
  const auto request = RequestForTest(true);
  Segments kanji, kana;
  Fill(&kanji, 1, false);
  Fill(&kana, 2, true);
  {
    CompoundHistoryRewriter writer(path);
    writer.Finish(request, kana);
    writer.Finish(request, kanji);
    Segments kanji_again;
    Fill(&kanji_again, 3, false);
    writer.Finish(request, kanji_again);
    ASSERT_TRUE(writer.Sync());
  }
  // A fresh rewriter over the same file is a restart: the pair and its
  // frequency order survive, undo does not.
  CompoundHistoryRewriter reader(path);
  Segments query;
  Fill(&query, 0, false);
  ASSERT_TRUE(reader.Rewrite(request, &query));
  EXPECT_EQ(query.conversion_segment(0).candidate(1).value, "自由化");
  EXPECT_EQ(query.conversion_segment(0).candidate(2).value, "自由か");
  Segments kanji_again;
  Fill(&kanji_again, 3, false);
  reader.Revert(kanji_again);
  Segments after_revert;
  Fill(&after_revert, 0, false);
  ASSERT_TRUE(reader.Rewrite(request, &after_revert));
  EXPECT_EQ(after_revert.conversion_segment(0).candidate(1).value, "自由化");
}

TEST_F(CompoundStorageTest, CorruptFileDisablesFeatureSafely) {
  const auto path = ConfigFileStream::GetFileName("user://compound_test.db");
  const std::string garbage = "not a compound history snapshot";
  {
    std::ofstream out(path, std::ios::binary);
    out << garbage;
  }
  const auto request = RequestForTest(true);
  CompoundHistoryRewriter rewriter(path);
  Segments kanji, kana, query;
  Fill(&kanji, 1, false);
  Fill(&kana, 2, true);
  Fill(&query, 0, false);
  // Neither learning nor display works, and nothing crashes.
  rewriter.Finish(request, kanji);
  rewriter.Finish(request, kana);
  EXPECT_FALSE(rewriter.Rewrite(request, &query));
  // The corrupt file is left untouched instead of being overwritten.
  std::ifstream in(path, std::ios::binary);
  const std::string contents((std::istreambuf_iterator<char>(in)),
                             std::istreambuf_iterator<char>());
  EXPECT_EQ(contents, garbage);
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

TEST(CompoundHistoryRewriterTest, ClearHistoryEntryForgetsPair) {
  CompoundHistoryRewriter rewriter;
  const auto request = RequestForTest(true);
  Segments kanji, kana, query;
  Fill(&kanji, 1, false);
  Fill(&kana, 2, true);
  Fill(&query, 0, false);
  rewriter.Finish(request, kanji);
  rewriter.Finish(request, kana);
  ASSERT_TRUE(rewriter.Rewrite(request, &query));
  // Candidate 1 is the inserted 自由化 pair candidate.
  ASSERT_EQ(query.conversion_segment(0).candidate(1).value, "自由化");
  EXPECT_TRUE(rewriter.ClearHistoryEntry(query, 0, 1));
  EXPECT_FALSE(rewriter.ClearHistoryEntry(query, 0, 1));
  Segments fresh;
  Fill(&fresh, 0, false);
  EXPECT_FALSE(rewriter.Rewrite(request, &fresh));
}

// Regression test for the round-1 dedup guard: it withheld the whole
// pair when either variant already existed. Only the existing variant
// itself must not be duplicated; its partner is still added, adjacent
// to it.
TEST(CompoundHistoryRewriterTest, ExistingPairValueStillGetsPartner) {
  CompoundHistoryRewriter rewriter;
  const auto request = RequestForTest(true);
  Segments kanji, kana;
  Fill(&kanji, 1, false);
  Fill(&kana, 2, true);
  rewriter.Finish(request, kanji);
  rewriter.Finish(request, kana);

  // 自由化 already present (not at the top): 自由か is inserted after it.
  Segments query;
  Fill(&query, 0, false);
  auto* first = query.mutable_conversion_segment(0);
  auto* other = first->add_candidate();
  other->key = "じゆう";
  other->value = "事由";
  auto* existing = first->add_candidate();
  existing->key = "じゆうか";
  existing->value = "自由化";
  existing->converted_segment_count = 2;
  ASSERT_TRUE(rewriter.Rewrite(request, &query));
  ASSERT_EQ(first->candidates_size(), 4);
  EXPECT_EQ(first->candidate(2).value, "自由化");
  EXPECT_EQ(first->candidate(3).value, "自由か");
  EXPECT_EQ(first->candidate(3).converted_segment_count, 2);
  // Rewriting again must not duplicate either variant.
  EXPECT_FALSE(rewriter.Rewrite(request, &query));
  EXPECT_EQ(first->candidates_size(), 4);

  // 自由か already present at the top: 自由化 is inserted after it.
  Segments reverse;
  Fill(&reverse, 0, false);
  auto* reverse_first = reverse.mutable_conversion_segment(0);
  reverse_first->mutable_candidate(0)->key = "じゆうか";
  reverse_first->mutable_candidate(0)->value = "自由か";
  reverse_first->mutable_candidate(0)->converted_segment_count = 2;
  ASSERT_TRUE(rewriter.Rewrite(request, &reverse));
  ASSERT_EQ(reverse_first->candidates_size(), 2);
  EXPECT_EQ(reverse_first->candidate(0).value, "自由か");
  EXPECT_EQ(reverse_first->candidate(1).value, "自由化");

  // Both present but separated: the later one moves next to the
  // earlier one instead of inserting copies.
  Segments separated;
  Fill(&separated, 0, false);
  auto* separated_first = separated.mutable_conversion_segment(0);
  for (const char* value : {"自由化", "事由", "自由か"}) {
    auto* c = separated_first->add_candidate();
    c->key = "じゆうか";
    c->value = value;
    c->converted_segment_count = 2;
  }
  // The intervening candidate covers both segments but must not
  // prevent a pair from moving past it unless protected.
  separated_first->mutable_candidate(2)->attributes =
      converter::Attribute::NO_LEARNING;
  ASSERT_TRUE(rewriter.Rewrite(request, &separated));
  ASSERT_EQ(separated_first->candidates_size(), 4);
  EXPECT_EQ(separated_first->candidate(1).value, "自由化");
  EXPECT_EQ(separated_first->candidate(2).value, "自由か");
  EXPECT_EQ(separated_first->candidate(3).value, "事由");
  EXPECT_FALSE(rewriter.Rewrite(request, &separated));
}

TEST(CompoundHistoryRewriterTest, DoesNotMoveProtectedPair) {
  CompoundHistoryRewriter rewriter;
  const auto request = RequestForTest(true);
  Segments kanji, kana, query;
  Fill(&kanji, 1, false);
  Fill(&kana, 2, true);
  rewriter.Finish(request, kanji);
  rewriter.Finish(request, kana);
  Fill(&query, 0, false);
  auto* first = query.mutable_conversion_segment(0);
  for (const char* value : {"自由化", "事由", "自由か"}) {
    auto* c = first->add_candidate();
    c->key = "じゆうか";
    c->value = value;
    c->converted_segment_count = 2;
    c->attributes = converter::Attribute::NO_LEARNING;
  }
  first->mutable_candidate(3)->attributes |= converter::Attribute::USER_DICTIONARY;
  EXPECT_FALSE(rewriter.Rewrite(request, &query));
  EXPECT_EQ(first->candidate(3).value, "自由か");
}

TEST(CompoundHistoryRewriterTest, SyntheticCandidateCannotActivatePair) {
  EndingDictionary dict;
  CompoundHistoryRewriter rewriter("", dict, dict);
  const auto request = RequestForTest(true);
  Segments kana, joined, query;
  Fill(&kana, 1, true);
  FillJoined(&joined, 2, "自由化");
  joined.mutable_conversion_segment(0)->mutable_candidate(0)->attributes =
      converter::Attribute::NO_LEARNING;
  rewriter.Finish(request, kana);
  rewriter.Finish(request, joined);
  Fill(&query, 0, false);
  EXPECT_FALSE(rewriter.Rewrite(request, &query));
  // A real (non-synthetic) confirmation may activate it.
  joined.mutable_conversion_segment(0)->mutable_candidate(0)->attributes = 0;
  rewriter.Finish(request, joined);
  EXPECT_TRUE(rewriter.Rewrite(request, &query));
}

TEST(CompoundHistoryRewriterTest, JoinedCommitsFormPair) {
  EndingDictionary dict;
  CompoundHistoryRewriter rewriter("", dict, dict);
  const auto request = RequestForTest(true);
  // 自由か confirmed as two segments, then 自由化 as one joined segment.
  Segments kana, joined_kanji, query;
  Fill(&kana, 1, true);
  FillJoined(&joined_kanji, 2, "自由化");
  Fill(&query, 0, false);
  rewriter.Finish(request, kana);
  EXPECT_FALSE(rewriter.Rewrite(request, &query));
  rewriter.Finish(request, joined_kanji);
  ASSERT_TRUE(rewriter.Rewrite(request, &query));
  EXPECT_EQ(query.conversion_segment(0).candidate(1).value, "自由か");
  EXPECT_EQ(query.conversion_segment(0).candidate(2).value, "自由化");

  // Both forms joined from the start: the boundary is accepted only
  // because the dictionary contains 自由 and the endings.
  CompoundHistoryRewriter joined_only("", dict, dict);
  Segments joined_kana, joined_query;
  FillJoined(&joined_kana, 1, "自由か");
  Fill(&joined_query, 0, false);
  joined_only.Finish(request, joined_kana);
  EXPECT_FALSE(joined_only.Rewrite(request, &joined_query));
  joined_only.Finish(request, joined_kanji);
  ASSERT_TRUE(joined_only.Rewrite(request, &joined_query));

  // Without a dictionary, a joined commit alone does not guess a split.
  CompoundHistoryRewriter no_dict;
  Segments no_dict_query;
  Fill(&no_dict_query, 0, false);
  no_dict.Finish(request, joined_kana);
  no_dict.Finish(request, joined_kanji);
  EXPECT_FALSE(no_dict.Rewrite(request, &no_dict_query));

  // Undo of the joined commit that completed the pair.
  CompoundHistoryRewriter undo("", dict, dict);
  undo.Finish(request, kana);
  undo.Finish(request, joined_kanji);
  undo.Revert(joined_kanji);
  Segments undo_query;
  Fill(&undo_query, 0, false);
  EXPECT_FALSE(undo.Rewrite(request, &undo_query));

  // Partial commits learn nothing: a partially consumed joined
  // candidate, and a two-segment commit whose second segment is not
  // fixed yet.
  CompoundHistoryRewriter partial("", dict, dict);
  Segments partial_joined;
  FillJoined(&partial_joined, 1, "自由化");
  partial_joined.mutable_conversion_segment(0)
      ->mutable_candidate(0)
      ->attributes = converter::Attribute::PARTIALLY_KEY_CONSUMED;
  partial.Finish(request, partial_joined);
  Segments partial_kana;
  Fill(&partial_kana, 2, true);
  partial_kana.mutable_conversion_segment(1)->set_segment_type(Segment::FREE);
  partial.Finish(request, partial_kana);
  Segments partial_query;
  Fill(&partial_query, 0, false);
  EXPECT_FALSE(partial.Rewrite(request, &partial_query));
  // Completing both forms afterwards still forms the pair.
  partial.Finish(request, kana);
  partial.Finish(request, joined_kanji);
  ASSERT_TRUE(partial.Rewrite(request, &partial_query));
}

TEST(CompoundHistoryRewriterTest, LearningLevelsGateRecordingAndDisplay) {
  CompoundHistoryRewriter rewriter;
  const auto request = RequestForTest(true);
  Segments kanji, kana, query;
  Fill(&kanji, 1, false);
  Fill(&kana, 2, true);
  Fill(&query, 0, false);
  // Read-only and no-history commits record nothing.
  rewriter.Finish(RequestWithLearningLevel(config::Config::READ_ONLY), kanji);
  rewriter.Finish(RequestWithLearningLevel(config::Config::NO_HISTORY), kana);
  rewriter.Finish(RequestWithLearningLevel(config::Config::DEFAULT_HISTORY,
                                           true),
                  kana);
  EXPECT_FALSE(rewriter.Rewrite(request, &query));
  rewriter.Finish(request, kanji);
  EXPECT_FALSE(rewriter.Rewrite(request, &query));
  rewriter.Finish(request, kana);
  // Read-only still re-presents what was learned earlier; no-history
  // and incognito do not.
  Segments read_only_query;
  Fill(&read_only_query, 0, false);
  EXPECT_TRUE(rewriter.Rewrite(
      RequestWithLearningLevel(config::Config::READ_ONLY), &read_only_query));
  Segments no_history_query;
  Fill(&no_history_query, 0, false);
  EXPECT_FALSE(rewriter.Rewrite(
      RequestWithLearningLevel(config::Config::NO_HISTORY), &no_history_query));
  Segments incognito_query;
  Fill(&incognito_query, 0, false);
  EXPECT_FALSE(rewriter.Rewrite(
      RequestWithLearningLevel(config::Config::DEFAULT_HISTORY, true),
      &incognito_query));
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

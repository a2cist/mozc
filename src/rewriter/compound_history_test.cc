#include "rewriter/compound_history.h"

#include <iostream>

int main() {
  using History = mozc::experimental::CompoundHistory;
  using Mode = History::Mode;
  constexpr auto learn = Mode::kLearn;
  constexpr auto read = Mode::kReadOnly;
  constexpr auto off = Mode::kDisabled;
  const History::Boundary key{U"じゆう", U"自由", U"か"};
  const History::Boundary other{U"こうりつ", U"効率", U"か"};
  History h(2);
  int errors = 0;
  auto check = [&](bool ok, const char* label) {
    if (!ok) {
      std::cerr << label << '\n';
      ++errors;
    }
  };
  check(h.Commit(key, U"化", 1, learn, true), "first");
  check(h.Lookup(key, read).empty(), "no invented sibling");
  check(!h.Commit(key, U"か", 2, off, true), "private");
  check(!h.Commit(key, U"か", 3, read, true), "read only");
  check(!h.Commit(key, U"か", 4, learn, false), "partial");
  check(!h.Commit(key, U"か", 0, learn, true), "no revert id");
  check(h.Lookup(key, read).empty(), "ignored observations");
  check(h.Commit(key, U"か", 5, learn, true), "second");
  check(h.Lookup(key, read).size() == 2, "activated");
  check(!h.Revert(4) && h.Revert(5) && !h.Revert(5), "undo once");
  check(h.Lookup(key, read).empty(), "undo activation");
  h.Commit(key, U"か", 6, learn, true);
  for (int i = 0; i < 100; ++i) h.Commit(key, U"化", 7 + i, learn, true);
  check(h.Lookup(key, read) ==
            std::vector<std::u32string>{U"自由化", U"自由か"}, "frequency");
  History::Boundary matched;
  check(h.Alternate(U"じゆうか", U"自由化", read, &matched) == U"自由か", "joined");
  check(matched.stem_reading == U"じゆう" && matched.stem == U"自由" &&
        matched.ending_reading == U"か", "original boundary");
  check(h.Alternate(U"じゆうか", U"自由か", read) == U"自由化", "reverse");
  check(h.Alternate(U"じゆうか", U"自由化", off).empty(), "disabled");
  check(h.Alternate(U"じゆうか", U"事由化", read).empty(), "another stem");
  check(h.Alternate(U"じゆうか", U"自由科", read).empty(), "third variant");
  check(h.Alternate(U"じゆうが", U"自由化", read).empty(), "other reading");
  History ambiguous;
  ambiguous.Commit(key, U"化", 1, learn, true);
  check(ambiguous.Alternate(U"じゆうか", U"自由化", read).empty(), "one only");
  ambiguous.Commit(key, U"か", 2, learn, true);
  const History::Boundary split{U"じゆ", U"自由", U"うか"};
  ambiguous.Commit(split, U"化", 3, learn, true);
  ambiguous.Commit(split, U"うか", 4, learn, true);
  check(ambiguous.Alternate(U"じゆうか", U"自由化", read).empty(), "ambiguous");
  check(ambiguous.Revert(4) &&
        ambiguous.Alternate(U"じゆうか", U"自由化", read) == U"自由か", "undo");
  History duplicate;
  for (const auto& b : {key, split}) {
    duplicate.Commit(b, U"化", 8, learn, true);
    duplicate.Commit(b, U"科", 9, learn, true);
  }
  check(duplicate.Alternate(U"じゆうか", U"自由化", read).empty(),
        "same alternate with ambiguous suffix reading");
  check(h.Lookup(key, off).empty(), "private lookup");
  check(h.Lookup({U"じゆ", U"自由", U"うか"}, read).empty(), "boundary");
  check(h.Lookup({U"じゆう", U"事由", U"か"}, read).empty(), "homophone");
  check(!h.Commit(key, U"科", 107, learn, true), "pair limit");
  check(!h.Commit(key, U"が", 108, learn, true), "wrong reading");
  check(!h.Commit(key, U"。", 109, learn, true), "punctuation");
  check(!h.Commit({U"きょう", U"今日", U"のてんき"}, U"の天気", 110,
                  learn, true), "sentence");
  check(!h.Commit({U"えー", U"AB", U"か"}, U"化", 111, learn, true), "ASCII");
  check(!h.Commit({U"じ", U"字", U"か"}, U"化", 112, learn, true), "short");
  h.Commit(other, U"か", 113, learn, true);
  h.Commit(other, U"化", 114, learn, true);
  h.Commit(other, U"化", 115, learn, true);
  check(h.Lookup(other, read) ==
            std::vector<std::u32string>{U"効率化", U"効率か"}, "rerank");
  check(h.Revert(115) && h.Lookup(other, read) ==
            std::vector<std::u32string>{U"効率か", U"効率化"}, "undo rank");
  const History::Boundary third{U"せいさく", U"制作", U"し"};
  check(!h.Commit(third, U"誌", 116, learn, true), "bounded");
  h.Clear();
  check(h.Lookup(key, read).empty() && !h.Revert(116), "clear");
  h.Commit(third, U"誌", 117, learn, true);
  h.Commit(third, U"し", 118, learn, true);
  check(h.Lookup(third, read) ==
            std::vector<std::u32string>{U"制作誌", U"制作し"}, "different suffix");
  const auto bytes = h.Serialize();
  History restarted;
  check(restarted.Restore(bytes), "load");
  check(restarted.Lookup(third, read) == h.Lookup(third, read), "restart");
  check(restarted.Alternate(U"せいさくし", U"制作し", read) == U"制作誌",
        "alternate after reload");
  check(!restarted.Revert(118), "no undo across sessions");
  for (std::size_t n = 0; n < bytes.size(); ++n)
    check(!restarted.Restore(bytes.substr(0, n)), "truncation");
  check(!restarted.Restore(bytes + "x"), "trailing bytes");
  check(!restarted.Restore("BAD1" + bytes.substr(4)), "version");
  check(restarted.Serialize() == bytes, "non-destructive failure");
  restarted.Clear();
  check(h.Restore(restarted.Serialize()) && h.Lookup(third, read).empty(),
        "empty snapshot");
  h.Commit(key, U"化", 119, learn, true);
  check(restarted.Restore(h.Serialize()) && restarted.Lookup(key, read).empty(),
        "pending stays inactive");
  restarted.Commit(key, U"か", 120, learn, true);
  check(restarted.Lookup(key, read).size() == 2, "cross-session activation");
  return errors != 0;
}

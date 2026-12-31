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
  check(!restarted.EraseVariant(U"じゆうか", U"事由化"), "erase other stem");
  check(!restarted.EraseVariant(U"じゆうが", U"自由化"), "erase other reading");
  check(restarted.EraseVariant(U"じゆうか", U"自由か"), "erase one side");
  check(restarted.Lookup(key, read).empty(), "pair deactivated by erase");
  check(restarted.Alternate(U"じゆうか", U"自由化", read).empty(),
        "no alternate after erase");
  check(!restarted.Revert(120), "erase clears undo");
  restarted.Commit(key, U"か", 121, learn, true);
  check(restarted.Lookup(key, read).size() == 2, "relearn after erase");
  restarted.InvalidateUndo();
  check(!restarted.Revert(121), "intervening commit ends undo window");
  check(restarted.Lookup(key, read).size() == 2, "invalidate keeps pair");

  // Pair insertion plan: an existing variant must not block its partner.
  {
    using mozc::experimental::PlanPairInsertion;
    using Values = std::vector<std::u32string>;
    const auto none = PlanPairInsertion(Values{U"自由", U"事由"}, U"自由化",
                                        U"自由か");
    check(none.missing == std::vector<int>({0, 1}) && none.insert_at == 1,
          "plan neither present");
    const auto first_only = PlanPairInsertion(
        Values{U"自由", U"事由", U"自由化", U"自由科"}, U"自由化", U"自由か");
    check(first_only.missing == std::vector<int>({1}) &&
              first_only.insert_at == 3,
          "plan partner after existing first");
    const auto second_only = PlanPairInsertion(
        Values{U"自由か", U"自由"}, U"自由化", U"自由か");
    check(second_only.missing == std::vector<int>({0}) &&
              second_only.insert_at == 1,
          "plan partner after existing second at top");
    const auto adjacent = PlanPairInsertion(
        Values{U"自由", U"自由か", U"自由化"}, U"自由化", U"自由か");
    check(adjacent.missing.empty() && adjacent.move_from == -1,
          "plan both adjacent");
    const auto separated = PlanPairInsertion(
        Values{U"自由", U"自由化", U"事由", U"自由か"}, U"自由化", U"自由か");
    check(separated.missing.empty() && separated.move_from == 3 &&
              separated.move_to == 2,
          "plan both separated moves later next to earlier");
    const auto empty = PlanPairInsertion(Values{}, U"自由化", U"自由か");
    check(empty.missing.size() == 2 && empty.insert_at == 0, "plan empty");
  }

  // Joined (single-segment) commits: 自由か confirmed as two segments,
  // then 自由化 confirmed as one joined segment completes the pair.
  {
    History joined;
    check(!joined.CommitJoined(U"じゆうか", U"自由化", 1, learn),
          "joined without observed boundary does not guess a split");
    check(joined.Commit(key, U"か", 2, learn, true), "split kana first");
    check(joined.Lookup(key, read).empty(), "still one variant");
    check(joined.CommitJoined(U"じゆうか", U"自由化", 3, learn),
          "joined kanji completes pair");
    check(joined.Lookup(key, read) ==
              std::vector<std::u32string>{U"自由か", U"自由化"},
          "pair order by frequency after joined commit");
    // Repeating the joined form updates frequency and can reorder.
    check(joined.CommitJoined(U"じゆうか", U"自由化", 4, learn),
          "joined repeat");
    check(joined.Lookup(key, read).front() == U"自由化",
          "joined repeat updates frequency");
    check(joined.Revert(4) &&
              joined.Lookup(key, read).front() == U"自由か",
          "undo joined repeat restores order");
    check(!joined.CommitJoined(U"じゆうか", U"自由化", 5, read),
          "joined read-only does not learn");
    check(!joined.CommitJoined(U"じゆうか", U"自由科", 6, learn),
          "joined third variant rejected");
    check(!joined.CommitJoined(U"じゆうが", U"自由化", 7, learn),
          "joined other reading rejected");
    check(!joined.CommitJoined(U"じゆうか", U"事由化", 8, learn),
          "joined other stem rejected");
    check(!joined.CommitJoined(U"きょうのてんき", U"今日の天気", 9, learn),
          "joined sentence rejected");
    // Ambiguous stored boundaries: do not learn from a joined commit.
    History ambiguous_joined;
    ambiguous_joined.Commit(key, U"か", 1, learn, true);
    ambiguous_joined.Commit(split, U"うか", 2, learn, true);
    bool observed = false;
    check(!ambiguous_joined.CommitJoined(U"じゆうか", U"自由化", 3, learn,
                                         &observed) && observed,
          "joined ambiguous boundary rejected without dictionary fallback");
    History synthetic;
    synthetic.Commit(key, U"か", 1, learn, true);
    check(!synthetic.CommitJoined(U"じゆうか", U"自由化", 2, learn,
                                   &observed, true) && observed,
          "synthetic variant cannot complete pair");
    synthetic.Commit(key, U"化", 3, learn, true);
    check(synthetic.CommitJoined(U"じゆうか", U"自由化", 4, learn,
                                  &observed, true),
          "synthetic active variant can update frequency");
    check(ambiguous_joined.Lookup(key, read).empty() &&
              ambiguous_joined.Lookup(split, read).empty(),
          "ambiguous joined commit learned nothing");
  }

  // Capacity: a store full of once-seen singletons evicts one instead of
  // blocking new pairs; undo restores the evicted group.
  {
    History full(2);
    const History::Boundary a{U"じゆう", U"自由", U"か"};
    const History::Boundary b{U"こうりつ", U"効率", U"か"};
    const History::Boundary c{U"じどう", U"自動", U"か"};
    full.Commit(a, U"化", 1, learn, true);
    full.Commit(b, U"化", 2, learn, true);
    check(full.Commit(c, U"化", 3, learn, true),
          "full store evicts once-seen singleton");
    check(full.Commit(c, U"か", 4, learn, true) &&
              full.Lookup(c, read).size() == 2,
          "new pair forms after eviction");
    History undo_eviction(1);
    undo_eviction.Commit(a, U"化", 1, learn, true);
    check(undo_eviction.Commit(b, U"化", 2, learn, true), "evict for undo");
    check(undo_eviction.Revert(2), "undo evicting commit");
    check(undo_eviction.Commit(a, U"か", 3, learn, true) &&
              undo_eviction.Lookup(a, read).size() == 2,
          "evicted group restored by undo");
    // Repeated singletons can be evicted if the store has no
    // less-frequent singleton; formed pairs still cannot be evicted.
    History kept(1);
    kept.Commit(a, U"化", 1, learn, true);
    kept.Commit(a, U"化", 2, learn, true);
    check(kept.Commit(b, U"化", 3, learn, true),
          "repeated singleton cannot block a new pair forever");
    check(kept.Revert(3) && kept.Commit(a, U"か", 4, learn, true),
          "undo restores repeated singleton");
    check(!kept.Commit(b, U"化", 5, learn, true),
          "formed pair is not evicted");
  }

  // Restart: frequency order and pending singletons survive a snapshot;
  // undo does not. Corrupt snapshots are rejected without side effects.
  {
    History before;
    before.Commit(key, U"か", 1, learn, true);
    before.Commit(key, U"化", 2, learn, true);
    before.Commit(key, U"化", 3, learn, true);
    before.Commit(other, U"か", 4, learn, true);
    const auto snapshot = before.Serialize();
    History after;
    check(after.Restore(snapshot), "restart restore");
    check(after.Lookup(key, read) ==
              std::vector<std::u32string>{U"自由化", U"自由か"},
          "restart keeps frequency order");
    check(after.Lookup(other, read).empty(),
          "restart keeps pending singleton inactive");
    check(!after.Revert(4), "restart has no undo");
    check(after.Commit(other, U"化", 5, learn, true) &&
              after.Lookup(other, read).size() == 2,
          "pending singleton pairs after restart");
    // Flip bytes at several positions: either rejected, or (for count
    // bytes) still a structurally valid snapshot; never a crash and a
    // failed restore leaves the current state untouched.
    for (std::size_t i = 4; i < snapshot.size(); i += 7) {
      std::string mutated = snapshot;
      mutated[i] = static_cast<char>(mutated[i] ^ 0x5a);
      History probe;
      probe.Commit(third, U"誌", 1, learn, true);
      probe.Commit(third, U"し", 2, learn, true);
      const auto probe_before = probe.Serialize();
      if (!probe.Restore(mutated)) {
        check(probe.Serialize() == probe_before,
              "failed restore is non-destructive");
      }
    }
    check(!after.Restore(std::string(1024, '\0')), "zero snapshot rejected");
    check(!after.Restore("MCH1"), "header-only snapshot rejected");
  }
  return errors != 0;
}

# 誤入力補正の検証

リポジトリ直下で実行する。

```sh
g++ -std=c++17 -Isrc tools/ime_typos/list_edits.cc -o /tmp/imecheck
/tmp/imecheck | python3 tools/ime_typos/check.py
cd src
bazelisk test //session:session_handler_test --test_filter='SessionHandlerTest.Oss*RomajiCommit' --test_output=errors
```

先頭の2行では、実装と共通のC++コードで補正案とスコアを生成し、標準ローマ字表の簡易変換とOSS辞書10ファイルで照合する。6通りの入力で「打ち間違い」が補正案の先頭になることを確認する。文節分割、候補の保護、辞書の圧縮、後続の並べ替えは対象外。

最後のテストではOSSエンジンに uchiamchigai と utomstigao を別々に送る。Spaceで変換し、2～3位に「打ち間違い」が一つだけあり、選択すると全文が確定して未確定部分が残らないことを検査する。この順位は試作の暫定基準。Windowsの実際のアプリでの表示は別途確認する。

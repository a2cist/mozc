# 人名の予測用辞書

開発用の小規模な試験辞書。入力履歴や個人辞書は取り込まない。
names.tsv はUTF-8の「読み、表記、出典ID」の3列をタブで区切る。
読みは4～48文字のひらがなと長音符。表記は1～48文字。
出典と利用条件を確認してから追加し、読みを人の目で確認する。
新しい出典IDの対応先はTSVのコメントに記録する。
現在はビルド時に組み込む方式で、更新後は再ビルドが必要。

リポジトリのルートから実行する。

    python3 tools/ime_names/generate.py
    python3 tools/ime_names/generate.py --check
    python3 tools/ime_names/test_generate.py
    cd src
    bazelisk test //rewriter:name_index_test //rewriter:name_prediction_rewriter_test //session:session_handler_test

合成データで検索範囲だけを計測する例（Linux、リポジトリのルートから）。
本番の辞書には合成データを混ぜない。候補の描画やMozc全体の処理時間は含まない。

    d=$(mktemp -d)
    mkdir "$d/rewriter"
    cp src/rewriter/name_index.h "$d/rewriter/"
    python3 tools/ime_names/synthetic.py > "$d/data.tsv"
    python3 tools/ime_names/generate.py --input "$d/data.tsv" --output "$d/rewriter/name_entries.inc"
    g++ -std=c++17 -O2 -I"$d" tools/ime_names/benchmark.cc -o "$d/bench"
    "$d/bench"

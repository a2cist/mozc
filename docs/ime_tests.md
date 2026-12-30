# 開発と検証

ローカルであればリポジトリ直下から `python tools/ime_dev/check_local.py`、`node tools/ime_dev/test_ci_summary.cjs` を実行する。C++17コンパイラとNode.jsが必要。前者は独立テストで、Mozc全体やWindowsの動作を保証しない。

Bazelが利用可能な環境では `src` で対象テストを実行する。
```sh
bazelisk test //rewriter:compound_history_rewriter_test //rewriter:romaji_typo_rewriter_test //rewriter:prediction_diversity_rewriter_test //rewriter:t13n_promotion_rewriter_test //session:session_handler_test -c dbg --test_output=errors
```

| ブランチ | 自動検証 |
|---|---|
| ime/preview-dev | Linuxの関連8ターゲット、Lint |
| ime/preview-validation | Linuxフルビルド・全テスト、Windows x64ビルド・全テスト・MSI、Lint |
| その他 | 従来の全プラットフォームCI |

Windows用のQtや依存関係、Bazelの既存キャッシュ設定を維持する。開発ブランチで対象テストが通った まとまった変更を検証ブランチにまとめる。過去のコミットの成功を最新版の成功として扱わない。

CI完了後の手順と実機での確認項目は `docs/custom_ime_preview.md` を参照。完全なWindows検証前にユーザーのPCへ導入しない。

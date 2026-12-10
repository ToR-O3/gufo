# バージョン別レポート

Gufo forkの測定・改修・調査記録を収録しています。各資料は作成当時の記録で、現行仕様とは区別してください。

[現行カスタム台帳](../customizations.md) · [共通ベンチ方針](../benchmark-policy.md)

## バージョン別

- [v0.41の統合・カスタム棚卸し・検証](../internal/reviews/v0410/README.ja.md) · [定例ベンチ・12列比較](../internal/reviews/v0410/benchmark/reports/v0410-qwen4-verified-20261210/report.ja.html)
- [v0.40の統合・検証](../internal/reviews/v0400/README.ja.md) · [定例ベンチ](../internal/reviews/v0400/benchmark/reports/v0400-review-20261205/report.ja.html) · [v0.39との比較](../internal/reviews/v0400/benchmark/reports/v0400-review-20261205/previous-v0390.ja.html) · [外部PLEの速度低下と修正](../internal/reviews/v0400/external-ple-decode.ja.md)
- [Qwen3.8-FNの共通エンジン移植と実機比較](../internal/reviews/v0400/flash-next-shared-engine.ja.md)
- [Orcaの思考・回答温度切り替えとAIME 2024の5条件比較](../internal/reviews/v0400/thinking-temperature.ja.md)
- [v0.39の統合・実機検証・定例ベンチ](../internal/reviews/v0390/README.ja.md)
- [v0.38.1の統合・検証](../internal/reviews/v0381/README.ja.md)
- [v0.37の検証と採用見送り](../internal/reviews/v0370/README.ja.md)

- [v0.36](v0.36/README.md) — 5文書
- [v0.35](v0.35/README.md) — 20文書
- [v0.34](v0.34/README.md) — 15文書
- [v0.33](v0.33/README.md) — 8文書
- [v0.31](v0.31/README.md) — 11文書
- [v0.30](v0.30/README.md) — 12文書
- [v0.28](v0.28/README.md) — 7文書
- [v0.27](v0.27/README.md) — 21文書
- [v0.26](v0.26/README.md) — 3文書
- [v0.25](v0.25/README.md) — 2文書
- [v0.23](v0.23/README.md) — 12文書
- [v0.22](v0.22/README.md) — 3文書
- [v0.21](v0.21/README.md) — 1文書
- [v0.19](v0.19/README.md) — 1文書
- [v0.17](v0.17/README.md) — 3文書
- [v0.16](v0.16/README.md) — 2文書
- [v0.15](v0.15/README.md) — 8文書
- [v0.14](v0.14/README.md) — 2文書
- [v0.13](v0.13/README.md) — 9文書
- [v0.12](v0.12/README.md) — 1文書
- [v0.9](v0.9/README.md) — 1文書
- [v0.8](v0.8/README.md) — 5文書
- [v0.7](v0.7/README.md) — 11文書
- [unversioned](unversioned/README.md) — 56文書
- [cross-version](cross-version/README.md) — 2文書

## 保存方針

- 版番号はディレクトリ、本文、同じ測定の併設資料で確認したものを使用。測定日だけから推定していません。
- パッチ版・比較対象・開発コミットは原文に保持しています。版を特定できないものはunversioned、版をまたぐ台帳等はcross-versionへ分離しました。
- 完全に同じ内容の複製は一つにまとめ、[対応表](manifest.json)で元ファイルを追えます。
- HTMLはダウンロードしてブラウザーで開けます。測定値は再計算していません。
- 個人ホームパスを匿名化。個人用設定、認証情報、巨大な生ログ、生成物や公式資料の複製は対象外です。
- 同梱していない参照はローカル保管と明示し、[参照一覧](local-references.json)に記録しました。未同梱は確認成功や試験合格を意味しません。
- 新しい検証記録はdocs/internal/reviews/に保存し、各版の採否と実測範囲を本文に示します。

## 対象範囲

保存済みのbenchmark/reports、benchmark/runs、local/updates、local/reportsにあるGufoのレポート・作業文書、および過去のコミット別台帳を対象にしました。モデル回答の生データや試験fixture、他アプリの個人設定、取得した公式文書、コピーしたソースツリーは除外しています。

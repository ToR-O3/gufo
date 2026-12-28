# v0.42 の記録

[全バージョン一覧](../README.md)

- [統合・カスタム台帳の見直しと実機検証](../../internal/reviews/v0420/README.ja.md)
- [定例ベンチ・v0.41との比較](benchmarks/v0420-review-20261217/README.md) · [全比較表（HTML）](benchmarks/v0420-review-20261217/report.ja.html)

2026年12月17日、Flash-NextとQwen4の4構成を測定しました。

- [3回の測定値と出力照合](benchmarks/v0420-review-20261217/summary.json)
- [ビルドと比較元](benchmarks/v0420-review-20261217/source-provenance.json)
- [モデルの版とファイル情報](benchmarks/v0420-review-20261217/model-files.json)
- [公式値の出典](benchmarks/v0420-review-20261217/official-provenance.json)

## Qwen4の並列生成と追加計測

- [GDNの状態をセッション別に更新する改修](../../internal/reviews/v0420/gdn-ar.ja.md)
- [改修前後の再計測と出力照合](benchmarks/v0420-gdn-20261217/gdn-verification.ja.md) · [比較表（HTML）](benchmarks/v0420-gdn-20261217/gdn-comparison.ja.html) · [個別値](benchmarks/v0420-gdn-20261217/gdn-measurements.json)
- [Orca Mix-33GのMTP・2並列で生じた速度差の調査](benchmarks/v0420-gdn-20261217/mtp-c2-investigation.ja.md) · [交互計測（HTML）](benchmarks/v0420-gdn-20261217/mtp-c2-investigation.ja.html) · [個別値](benchmarks/v0420-gdn-20261217/mtp-c2-evidence.json)

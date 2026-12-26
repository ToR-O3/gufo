# v0.44 の記録

[全バージョン一覧](../README.md)

- [統合・検証記録](../../internal/reviews/v0440/README.ja.md)
- [定例ベンチ・v0.42との比較](benchmarks/v0440-review-20261225/README.md) · [全比較表（HTML）](benchmarks/v0440-review-20261225/report.ja.html)

2026年12月25日、Flash-NextとQwen4の4構成を各3回測定しました。Flash-Nextの単独生成は履歴128Kまで、固定負荷のメモリは履歴なしと16Kを収録しました。Unsloth Qwen4の単独MTPは反復文12Kで規定長に届かず、この条件を速度集計から除外しました。

- [3回の測定値と出力照合](benchmarks/v0440-review-20261225/summary.json)
- [ビルドと比較元](benchmarks/v0440-review-20261225/source-provenance.json)
- [モデルの版とファイル情報](benchmarks/v0440-review-20261225/model-files.json)
- [公式値の出典](benchmarks/v0440-review-20261225/official-provenance.json)

## 高速化の検証

- [高速化前の実機検査](../../internal/reviews/v0440/validation.ja.md)
- [改善候補と適用条件](../../internal/reviews/v0440/optimization.ja.md)
- [実機比較と採否](../../internal/reviews/v0440/qualification.ja.md) · [測定値](../../internal/reviews/v0440/qualification.json)

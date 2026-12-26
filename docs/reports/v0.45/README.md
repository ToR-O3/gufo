# v0.45 の記録

[全バージョン一覧](../README.md)

- [統合・検証記録](../../internal/reviews/v0450/README.ja.md)
- [定例ベンチ・v0.44との比較と追加4構成](benchmarks/v0450-review-20261226/README.md) · [全比較表（HTML）](benchmarks/v0450-review-20261226/report.ja.html)

2026年12月26日、定例4構成に自作Qwen4 LangFix＋外部Engram Q8_0（MTP・DFlash2）とGlimmer 1.5のUnsloth版・CHiPS版を加え、計8構成を各3回測定しました。Unsloth Qwen4の単独MTPは反復文12Kで規定長に届かず、この条件を速度集計から除外しました。

- [3回の測定値と出力照合](benchmarks/v0450-review-20261226/summary.json)
- [ビルドと比較元](benchmarks/v0450-review-20261226/source-provenance.json)
- [モデルの版とファイル情報](benchmarks/v0450-review-20261226/model-files.json)
- [公式値の出典](benchmarks/v0450-review-20261226/official-provenance.json)

## 数値検証と高速化

- [v0.44とv0.45のQwen数値比較](../../internal/reviews/v0450/numerical.ja.md) · [集計](../../internal/reviews/v0450/numerical.json)
- [Qwen4とGlimmer 1.5の最適化](../../internal/reviews/v0450/optimization.ja.md) · [測定値](../../internal/reviews/v0450/optimization.json)

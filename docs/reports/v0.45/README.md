# v0.45 の記録

[全バージョン一覧](../README.md)

- [統合・検証記録](../../internal/reviews/v0450/README.ja.md)
- [定例ベンチ・v0.44との比較と追加4構成](benchmarks/v0450-review-20261226/README.md) · [全比較表（HTML）](benchmarks/v0450-review-20261226/report.ja.html)

2026年12月26日に定例4構成を測定し、2026年12月27日に追加4構成を改修後の実行ファイルで各条件3回測り直しました。対象は自作Qwen4 LangFix＋外部Engram Q8_0（MTP・DFlash2）とGlimmer 1.5のUnsloth版・CHiPS版（DFlash2）です。Unsloth Qwen4の単独MTPは反復文12Kで規定長に届かず、この条件を速度集計から除外しました。

- [NemoSandの定例ベンチ](benchmarks/v0450-review-20261226/report.ja.html#nemosand) · [動作検証](../../internal/models/nemochonk-nano/nemosand/V045.ja.md)（12月29日、改修版を各条件3回、計282件と冷間起動3回）
- [NemoSandのEngram先読み抑制](benchmarks/nemosand-readahead-20261228/README.md) · [実測と照合結果](benchmarks/nemosand-readahead-20261228/results.json)（4K〜128Kを含む単独・固定負荷と温度1並列、短文・逆順比較）
- [NemoSandのEngram並列読み込み](benchmarks/nemosand-gather-20261229/README.md)（12月29日、直列・並列初版・採用版の比較とQ8_0キャッシュ、重複除去の検証）
- [NemoSandの履歴コピー、Engram読み込み、本文生成と思考強度の切り替え](benchmarks/nemosand-gather-20261229/four.ja.md)（12月29日）
- [3回の測定値と出力照合](benchmarks/v0450-review-20261226/summary.json)
- [ビルドと比較元](benchmarks/v0450-review-20261226/source-provenance.json)
- [モデルの版とファイル情報](benchmarks/v0450-review-20261226/model-files.json)
- [公式値の出典](benchmarks/v0450-review-20261226/official-provenance.json)

## 数値検証と高速化

- [v0.44とv0.45のQwen数値比較](../../internal/reviews/v0450/numerical.ja.md) · [集計](../../internal/reviews/v0450/numerical.json)
- [Qwen4とGlimmer 1.5の最適化](../../internal/reviews/v0450/optimization.ja.md) · [測定値](../../internal/reviews/v0450/optimization.json)
- [自作Qwen4の追加検証・Engram、MTP、長文キャッシュの5案](benchmarks/qwen4-five-20261227/README.md)
- [自作Qwen4の128K通常文・DFlash2とMTPの処理時間、照合幅の比較](benchmarks/qwen4-dflash2-128k-20261227/README.md)
- [自作Qwen4の128K通常文・DFlash2とMTPの8案、先頭候補の選択と90 tok/sまでの差](benchmarks/qwen4-90-20261227/README.md)
- [自作Qwen4の128K通常文・重みの配置、GDN、候補選択、Engram先読みの追加8案](benchmarks/qwen4-layout-20261227/README.md)
- [Glimmer 1.5のDFlash2と128Kデコードの処理別比較](benchmarks/glimmer-decode-20261226/README.md) · [測定値](benchmarks/glimmer-decode-20261226/summary.json)
- [Glimmer 1.5のFFNの処理別比較とDFlash2実測](benchmarks/glimmer-ffn-20261226/README.md) · [測定値](benchmarks/glimmer-ffn-20261226/summary.json)
- [Glimmer 1.5の長文AttentionとDFlash2の採用効率](benchmarks/glimmer-long-20261226/README.md) · [測定値](benchmarks/glimmer-long-20261226/summary.json)
- [Glimmer 1.5の投影処理とCHiPSの混合量子化](benchmarks/glimmer-projections-20261226/README.md) · [測定値](benchmarks/glimmer-projections-20261226/summary.json)
- [Glimmer 1.5とDFlash2の先頭候補の分析・別候補の照合](benchmarks/glimmer-first-20261227/README.md) · [測定値](benchmarks/glimmer-first-20261227/summary.json)
- [Glimmer 1.5の多段照合とCHiPSの128K通常文](benchmarks/glimmer-tree-20261227/README.md) · [測定値](benchmarks/glimmer-tree-20261227/summary.json)
- [Glimmer 1.5 CHiPSの128K通常文とDFlash2の追加検証](benchmarks/glimmer-five-20261227/README.md) · [測定値](benchmarks/glimmer-five-20261227/summary.json)

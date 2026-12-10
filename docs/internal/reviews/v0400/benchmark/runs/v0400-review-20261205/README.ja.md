# v0.40.0 定例ベンチ実行記録

外部Q8_0 PLEの23項目を修正版 `0b7c70ce` の実測に差し替えた。単独MTP通常文の8履歴長×3回、通常文の単独AR対照、通常文MTPの8並列×3回は、同じ修正版で先に保存していた要求・応答を照合して使った。残る21ジョブを追加実行し、単独MTPのジョブでは反復文を測った。外部PLEのシステムメモリは追加測定区間の実測。内蔵PLE・DFlash2には初回 `daf9a908` の実測を使用した。

外部PLE＋MTPの通常文・履歴なしは、修正前29.66から修正後42.35 tok/sに回復した。外部PLEの8件同時はv0.39との比較で84.83 → 86.54 tok/s（+2.0%）。8件同時・通常文では、内蔵PLEのARが95.97 → 93.94 tok/s（-2.1%）、DFlash2が46.26 → 99.47 tok/s（+115.0%）。 表に載せた単独測定で、同じ入力に対する版間の回答一致は190/192件。 同時利用の版間一致は504/504回答。

- [定例ベンチ](../../../../../../reports/v0.40/benchmarks/v0400-review-20261205/report.ja.html)と[v0.39との比較](../../../../../../reports/v0.40/benchmarks/v0400-review-20261205/previous-v0390.ja.html)
- [全条件の集計](summary.json)、[前回との差と回答照合](previous-comparison.json)、[完走・ドラフト使用の検査](release-check.json)
- [今回測定した項目と再利用した記録](external-ple-update.json)、[バイナリ](source.json)、[モデル](model-identities.json)、[上流の出典](official-reference-provenance.json)
- [測定時間](timing.json)、[メモリ監視の網羅性](telemetry-coverage.json)、[同一版での変動](unchanged-ar-control.json)

各要求の入力・応答とログの原本はローカルのベンチ実行フォルダに保管した。

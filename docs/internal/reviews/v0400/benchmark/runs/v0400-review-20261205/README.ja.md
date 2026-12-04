# v0.40.0 定例ベンチ実行記録

実測対象は `daf9a908`。3構成で条件ごとに3回測定し、69項目を収録した。8件同時・通常文では、内蔵PLEのARが95.97 → 93.94 tok/s（-2.1%）、DFlash2が46.26 → 99.47 tok/s（+115.0%）。 表に載せた単独測定で、同じ入力に対する版間の回答一致は190/192件。 同時利用の版間一致は504/504回答。

- [定例ベンチ](../../reports/v0400-review-20261205/report.ja.html)と[v0.39との比較](../../reports/v0400-review-20261205/previous-v0390.ja.html)
- [全条件の集計](summary.json)、[前回との差と回答照合](previous-comparison.json)、[完走・ドラフト使用の検査](release-check.json)
- [バイナリ](source.json)、[モデル](model-identities.json)、[上流の出典](official-reference-provenance.json)
- [測定時間](timing.json)、[メモリ監視の網羅性](telemetry-coverage.json)、[同一版での変動](unchanged-ar-control.json)

各要求の入力・応答とログの原本はローカルのベンチ実行フォルダに保管した。

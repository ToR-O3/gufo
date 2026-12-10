# v0.39 定例ベンチの実行記録

2026年12月4日に、回避パッチ適用済みの製品 `c322dc7a` を計測しました。Flash-Next UD-IQ4_XS、WSL・gfx1151・ROCm 10.1で、内蔵PLE＋MTP、外部PLE Q8_0＋MTP、内蔵PLE＋DFlash2の各条件を3回測定し、69項目が完走しました。通常サービスの復帰時はv0.36で `/ready` と短いHTTP生成を確認しました。

- [定例ベンチ（HTML）](../../../../../../reports/v0.39/benchmarks/v0390-gdn-review-20261204/report.ja.html)と[v0.36からの変化（HTML）](../../../../../../reports/v0.39/benchmarks/v0390-gdn-review-20261204/previous-v0360.ja.html)
- [全項目の集計](summary.json)と[版間の速度差・回答照合](previous-comparison.json)
- [3回分の完走確認](release-check.json)と[測定時間](timing.json)
- [製品の識別情報](source.json)と[モデルの識別情報](model-identities.json)
- [監視の網羅性](telemetry-coverage.json)と[上流参考値の版・ファイルハッシュ](official-reference-provenance.json)

元の実行ログと個別のHTTP要求・応答はローカルのベンチ記録に保管しています。

# v0.36とv0.39に共通する並列AR不一致の実機記録

[統合ブランチの調査報告](../../../../v036-comparison.ja.md)と[集計結果](../../../../v036-comparison.json)に判定を記録した。再集計はこのディレクトリで `python3 summarize.py` を実行する。

| 照合する内容 | 原記録 |
|---|---|
| 入力、GPUの経路、Dockerの識別情報 | 環境（ローカル記録 `environment.json`）、関数のソースハッシュ（ローカル記録 `source-hashes.json`）、抽出したデバイス関数の比較（ローカル記録 `isa/symbols.py`） |
| 通常版v0.36のHTTP応答とネイティブでの再発 | HTTP各回答集計（ローカル記録 `v036-http/verified.json`）、全スコア差（ローカル記録 `v036-native-default/output.log`）、4要素だけを戻した実験（ローカル記録 `v036-gdn-oracle-repeat/output.log`） |
| ROCrの固定CWSRパッチを除いた場合 | 比較条件（ローカル記録 `compare-runtime.py`）、実行中のライブラリ（ローカル記録 `rocr-base-oracle/loaded-runtime.json`）、数値検算（ローカル記録 `rocr-base-oracle/output.log`） |
| 読み元をコピーに移す対照 | 元を読む（ローカル記録 `v039-gdn-read-inplace/output.log`）、コピーを読む（ローカル記録 `v039-gdn-read-copy/output.log`）、両腕の同一ソース（ローカル記録 `model-variants/read-source.cpp`） |
| 書き込みを待つ候補 | 再発（ローカル記録 `v039-store-wait-return/output.log`）、このためHTTPへ進めなかった条件（ローカル記録 `product-candidate/verify-product.py`） |
| 公式7.2.3ユーザー空間ライブラリとWSLブリッジ | 署名検証（ローカル記録 `vendor-723/signature.log`）、パッケージ（ローカル記録 `vendor-723/manifest.json`）、実行時マッピング（ローカル記録 `vendor723-stock/loaded-runtime.json`）、GPU試験（ローカル記録 `vendor-sequence.py`）、ブリッジの対照（ローカル記録 `dxg-sequence.py`） |
| HIP・COMGRを同一にしたROCrとブリッジの比較 | 7.2.3側の検算（ローカル記録 `vendor723-oracle/output.log`）、10.1用の組で起きた4要素の破損と修復（ローカル記録 `vendor723-rocr10-dxg10-oracle/output.log`）、10.1用を実際にロードした記録（ローカル記録 `vendor723-rocr10-dxg10-oracle/loaded-runtime.json`） |
| 全ステップでの状態の検算 | 2回計算の検算（ローカル記録 `model-variants/continuous-check.cpp`）、3回計算の検算（ローカル記録 `model-variants/triple-check.cpp`）、2回計算で判定不能となった記録（ローカル記録 `v039-validated-complete/output.log`） |
| セッション別の既存演算への切替 | 対象を絞ったパッチ（ローカル記録 `session-candidate/candidate.patch`）、適用元（ローカル記録 `session-candidate/source.json`）、ネイティブでの独立追試（ローカル記録 `v039-session-ar-return/output.log`）、HTTPの実行条件（ローカル記録 `v039-session-http/run-window.py`） |
| AMD版Clang 24と上流Clang 23の対照 | ソースの抽出範囲（ローカル記録 `model-variants/paired-source.json`）、GDN命令と実行ファイルの識別情報（ローカル記録 `compiler-study.json`）、同一の起動と実機試験（ローカル記録 `compiler-sequence.py`） |

実験ごとの `command.json` が起動引数、`binary.json` が入口のSHA-256、`output.log` が生成した全行、`result.json` が実行結果、`restored.json` が通常サービス復帰後の応答。ランタイムを交換した場合は `loaded-runtime.json` に実際の子プロセスのマッピングと検査バイナリのSHA-256を保存した。

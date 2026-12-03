# Qwen3.8-Flash-Next 並列生成のGPU状態破損

2026年12月3日の原因調査。数値は実機で作成したバイナリ記録から再集計できる。[判定と版ごとの結果](../../../../parallel-ar-cause.ja.md)

|対象|保存物|
|---|---|
|再集計|集計スクリプト（ローカル記録 `analyze.py`）、[JSON出力](../../../../parallel-ar-cause.json)。このディレクトリで `python3 analyze.py` を実行すると標準出力に再生成する|
|v0.39.0での最初のずれ|モデルログ（ローカル記録 `model-shadow-1/output.log`）、FP32の状態・入力・出力（ローカル記録 `model-shadow-1/model-capture.bin`）、診断コード（ローカル記録 `shadow.cpp`）|
|v0.39.0で破損部だけを戻した結果|実機ログ（ローカル記録 `model-oracle-repair/output.log`）、状態を戻す診断コード（ローカル記録 `repair.cpp`）、単独対照との比較（ローカル記録 `repair-test.cpp`）|
|公式演算の単体試験|試験コード（ローカル記録 `official-plain.cpp`）、繰り返し試験（ローカル記録 `store-controls/arms.json`）、実行環境（ローカル記録 `store-controls/command.json`）|
|入力語の混入・休止条件|識別値の初期化と試験コード（ローカル記録 `official-tagged.cpp`）、全6試行（ローカル記録 `tag-and-pace/arms.json`）、休止ありの破損例（ローカル記録 `tag-and-pace/1-official-tagged/capture.bin`）|
|単純な演算での対照|バッチ記述子を使わない積和（ローカル記録 `official-direct.cpp`）、全10試行（ローカル記録 `last-discriminators/arms.json`）|
|試験的に状態の書き込み方を変えた結果|実モデル6巡（ローカル記録 `model-store-order/output.log`）。6巡とも8スロット×128ステップで一致。複数の変更で短い試験の再現率が変動したため、この結果で製品修正の採否は決めていない|
|v0.38.1での独立再試験|同じ演算の2回実行（ローカル記録 `model-38-step/output.log`）、破損部だけを戻す試験（ローカル記録 `model-38-repair/output.log`）、[両版のカーネルハッシュとFP64計算](../../../../parallel-ar-cause.json)|

各試験ディレクトリの `command.json` に起動引数、`binary.json` に診断バイナリのSHA-256、`result.json` に終了コード、`restored.json` に通常サービスの復帰結果を保存した。複数条件を回す試験の `result.json` は全条件の実行完了を表し、条件別の判定は `arms.json` にある。単体試験の反復番号・要素番号・生成ステップは0始まり。

# Qwenの出力と内部状態の回帰試験

[改善候補と基準版](../../../docs/internal/reviews/v0440/optimization.ja.md) · [機能試験一覧](../README.md) · [UMA復帰後の作業計画](../../../docs/internal/reviews/v0440/resume-plan.ja.md)

v0.44の実モデル試験は[検証記録](../../../docs/internal/reviews/v0440/qualification.ja.md)を参照。v0.45の実モデル比較は[数値比較の記録](../../../docs/internal/reviews/v0450/numerical.ja.md)を参照。通常版のコンテナと起動設定には触れない。

## 今すぐ確認できる範囲

リポジトリのルートで Python 3.11 以降を使う。最初の2行の検査はリポジトリのみで実行できる。最後は過去のローカル保存データも必要になる。

```sh
python3 -m unittest discover -s tests/functional/qwen_regression -v
git apply --check tests/functional/qwen_regression/diagnostic.patch
python3 tests/functional/qwen_regression/replay.py /home/Yuki/workspace/Gufo/docs/benchmark/runs
```

[replay.py](replay.py) は過去の不一致を再検出し、修正後の一致件数も合うか確認する。旧版の不一致を見つけられなかった場合もエラーにする。以下は保存データを読み直した結果で、v0.44の生成結果には含めない。

|元の記録|再判定した内容|
|---|---|
|[Orcaの512分割](../../../docs/internal/models/qwen4-35b-a3b/orca-mix-33g/CAUSE.ja.md)|当時の8番目の文書と入力ハッシュが一致。4巡中3巡目にその文書の出力ハッシュだけが単独と異なった。50トークン目という位置は当時の原因調査による。保存ハッシュ単体から位置は復元できない。|
|[Flash-Nextの8並列](../../../docs/internal/reviews/v0390/build-rust-audit.ja.md)|v0.39対策前の保存HTTP応答8件の本文は一致。内部の差を調べるため、実機では専用の全語彙比較も行う。|
|[v0.41のOrca MTP](../../../docs/internal/reviews/v0410/README.ja.md)|4・6・8並列の一致数は修正前0/54、修正後54/54。|
|[v0.42の並列AR](../../../docs/internal/reviews/v0420/gdn-ar.ja.md)|Orca 6並列は17/18から18/18、Unsloth 2並列は5/6から6/6。定例ベンチの該当分を比較した。別の診断記録では第12層・位置2,135の状態差が出力109トークン目の分岐に先行した。|
|[v0.43の分割とキャッシュ](../../../docs/internal/reviews/v0430/README.ja.md)|両モデルとも分割を含む8件が単独と一致。分割なしの記録を除外。UnslothでRAM・ディスク継続の両方が全文再計算と42トークン目から異なった。|

## 実機で取得するケース

`--model` は `orca`（Mix-33G）、`unsloth`（UD-Q4_K_XL）、`flash`（Flash-Next内蔵PLE）。1回の取得で1モデル・1ケースを実行する。各要求の出力は128トークン、温度0、コンテキスト4,096。並列生成は思考オフ。分割・復元ではチャットテンプレートを通さない。サンプリング品質や長文容量はこの検査の対象外。

|ケース|対象|検査する履歴|
|---|---|---|
|`split`|Orca・Unsloth|入力2,048、presence_penalty 1.5、キャッシュなし。単独一括と同一入力8件。1件以上で同じ要求の進捗が512→2,048に到達したことをログで確認。分割されなければ判定保留。|
|`cache`|Orca・Unsloth|2,060トークンの入力と生成後2,188トークンを保存。11トークン追加時に、RAM復元、再起動後のディスク復元、全文再計算を比較する。元の入力の再送も検査する。|
|`ar`|全モデル|Orca 6並列、Unsloth 2並列は各3巡×4起動。Flash-Nextは8並列3巡に加え、既存の専用試験で開始を0・1・4・9・20・41・57・69ステップずらし、8枠×128ステップ×2回の全語彙を単独と照合する。|
|`mtp`|全モデル|Qwen4は4・6・8並列×各3巡、計54件。Flash-Nextは1・8並列×各3巡。単独ARを対照にする。|
|`mtp2`|Orca|MTP 2並列を3巡。採択数、提案数、ラウンド数、復元時間、生成時間も残す。|
|`distinct`|Orca・Unsloth|異なる8入力を各2,039トークンに揃え、各入力の単独ARと4・6・8並列MTPを照合。候補は基準版の確定済み入力を再利用する。|
|`dflash2`|Flash-Next|1・8並列×各3巡。実際のドラフト処理と単独ARとの一致を確認する。|

チャットは1トークンの準備要求に続き、Qwen4は2,039、Flash-Nextは2,040トークン全量を復元する。追加Prefill 0、実行幅、実際のドラフト数、完了理由を検査する。各プロセスの起動条件とログ、要求と未加工の応答、各巡の経過時間、全GGUF分割ファイルと実行ファイルのSHA-256、比較ツールの版を保存する。版とイメージID、ツールチェーンは呼び出し側が指定するので、実際のビルド記録と照合する。

## UMA復帰後の手順

1. 検証専用のDocker環境で、GPU利用とホスト全体のメモリ確保余力を確認する。確保余力は観測用とし、[Flash-Nextの実測](../../../docs/internal/reviews/v0450/numerical.ja.md)を踏まえて、固定の空き容量で起動を制限したり自動停止したりしない。ホストにポートを公開せず、ビルドと同時実行しない。検査はコンテナ内の `127.0.0.1:18078` を使用する。取得先だけを書き込み可能にし、各回で新規ディレクトリを指定する。
2. まず無変更の基準版で取得し、同じ版を別起動して再現性を調べる。基準版ですでに出た差は残す。今回確認した保存バイナリは `1d20cc66f6326767972f27353061d57d1a82258f`、SHA-256 は `dac067c0a78ce7bddf6eb7dd6f0afbaf45cb0114fb8a3ebf5b29469b63d0b4bd`。対象2ソースは作業先の `eb8ce1ed` と同一。別ビルドを混ぜない。
3. 変更を試すときは1件ずつ、同じツールチェーン・モデル・入力・履歴で候補を取得する。最初に通常版を比較し、内部の検査には両者とも診断用コピーを使う。差が出た位置と実行経路を確認するまで速度だけで採用しない。

下記は復帰後にコンテナ内で使う例。変数には実際のパス、イメージID（`sha256:` と64桁）、ソースの40桁のコミット、同じビルド環境を識別する文字列を渡す。入力とスクリプトを含むこのフォルダ全体を `/probe` に、結果用のディレクトリを `/results` にマウントする。

```sh
python3 /probe/capture.py --run-live --model orca --case split \
  --binary "$BASE_BIN" --weights "$ORCA" --out /results/base-split \
  --revision "$BASE_REV" --image "$BASE_IMAGE" --toolchain "$TOOLCHAIN"

python3 /probe/capture.py --run-live --model orca --case split \
  --binary "$TEST_BIN" --weights "$ORCA" --out /results/test-split \
  --revision "$TEST_REV" --image "$TEST_IMAGE" --toolchain "$TOOLCHAIN" \
  --reference /results/base-split
```

Flash-Nextの `ar` は `--gdn-test` で同じ版の `qwen38_flash_next_continuation_adapter_test` を指定し、ビルド時の位置で [gdn-ar-c8.txt](../../../src/models/qwen38_flash_next/tests/fixtures/gdn-ar-c8.txt) を読めるようにする。終了77やログ不足は未検証。Flash-Nextの `mtp` と `dflash2` は対応する別体GGUFを `--draft` で指定する。分割モデルは先頭のGGUFを指定する。

### 内部診断

v0.45のQwen4では、別のソースコピーに [diagnostic.patch](diagnostic.patch) と[通常生成の記録用差分](../../../docs/internal/reviews/v0450/diagnostic-runner.patch)を両方適用してビルドし、取得時に `--diagnostic` を指定した。後者は通常の選択を記録し、先頭の事前確認を二重に数えないために使う。製品ツリーには適用しない。

- 通常チャットのSSEは本文を比較し、差の位置を文字単位で示す。分割・復元ではトークン片とlogprobsも比較する。SSEのチャンクをトークンとして数えない。
- 診断版では採択したトークンID、選択した生スコアのビット列、全語彙のスコア列のSHA-256、ドラフト候補と採否を保存する。アドレスは同一巡の照合にだけ使う。
- 並列ARの第12層は位置2,135と2,136のGDN状態のSHA-256と要素445,308を記録する。Qwen4の並列MTPでは、8行を超えた検証バッチの各層・行のexpert IDを保存する。同一層・同一バッチ内で重複した選択数を集計する。検証行数はHTTPの最大並列幅から推定しない。
- 診断時は同期と読み戻しが増えるため時間判定を行わない。診断版と通常版の比較も拒否する。

## 保存データのみで再判定

```sh
python3 /probe/compare.py /results/base-split
python3 /probe/compare.py /results/base-split /results/test-split
```

保存時と同じ比較ツールを使う。終了0は指定した検査範囲で一致、1は出力・スコア・状態の不一致、2は不足や比較条件の相違、3はドラフトや振り分けの差、または時間の要確認。単独と並列が両方同じように変わっても基準版との差を検出する。基準版で既知の不一致も合格扱いにはしない。各要求・段階で5%以上かつ10 ms以上の遅延を抽出し、該当する履歴だけ交互計測で再確認する。

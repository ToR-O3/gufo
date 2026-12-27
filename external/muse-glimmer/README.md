# Muse Glimmer 1.5 の外部拡張

[franzmoca/muse-glimmer-gufo-extension v0.6.1](https://github.com/franzmoca/muse-glimmer-gufo-extension/tree/d13081140a96c32a291b989871da3e7aee9a6361) を使う。Gufo本体と同じソースツリーに拡張の全体を複製せず、固定版に対する差分をこのディレクトリで管理する。適用先は新しいディレクトリを指定する。元のチェックアウトやGGUFは書き換えない。

## ビルド

Gufoのルートで実行する。標準の開発環境に加え、Git、tar、patch が必要。既にクローンがある場合は `git clone` を省ける。

```bash
mkdir -p build
git clone --branch v0.6.1 --depth 1 https://github.com/franzmoca/muse-glimmer-gufo-extension.git build/muse-upstream
external/muse-glimmer/prepare.sh build/muse-upstream build/muse-local
cmake --preset release -DGUFO_EXTENSIONS_FROM_LOCK=OFF \
  '-DGUFO_EXTENSIONS=qwen;qwen38_flash_next;qwen4_35b_a3b;qwen4_routed_iq4;muse_glimmer' \
  "-DGUFO_EXTENSION_DIRS=$PWD/external/qwen4-routed-iq4;$PWD/build/muse-local"
cmake --build --preset release --parallel 4 --target gufo
```

## 使い方

`MODEL` は Unsloth UD-Q4_K_XL または CHiPS Abliterated JP-Agent Mac32GB Q4_K_M の本体、`DRAFT` は Glimmer 1.5 用 Q4_K_M DFlash2 のパス。通常生成は `--speculative off` を指定し、`--dflash-model` を省く。

```bash
build/release/gufo serve --sessions 1 llm --model "$MODEL" \
  --speculative dflash2 --dflash-model "$DRAFT" \
  --think auto --thinking-temperature 0.93 --temperature 0.60
```

- CHiPSの `llama4` 表記はアーキテクチャ、語彙・結合規則の件数、トークン列、結合規則、トークン種別が検証済みのGlimmerと一致する場合に限り受け付ける。元から対応する `inkling2` は従来の経路を通す。
- ARでは入力文から候補を探す処理も無効にする。DFlash2使用時はこの処理を残す。
- 思考と回答の境界には、宛先が `self` かどうかを判定する拡張の出力処理を使う。通常の選択と投機候補の照合で同じ判定を用いる。思考温度を省略した場合は固定温度を維持する。
- GGUFの投影がすべてQ8入力を読むときだけ、正規化したFP32の書き出しを省く。Q5_KとQ6_Kでは同時に保持する演算データを減らした。Q6_Kの最終ブロックが113〜127行の場合は、全タイルに有効な行があるため通常の128行処理を使う。範囲外の読み書きは従来と同じ条件で防ぐ。
- 1〜16行の均一・非均一Q4_KとQ5_K投影で、WMMAの入力を入れ替え、重みを分割して先読みする。FFNで使った方法をAttentionの入出力や語彙への投影にも適用し、積和の順序を保つ。
- 形式別の第2グループがQ6_Kの2行列で、128出力行単位のブロックが計4個以下なら別ストリームとの同期を省く。さらに1〜16行で4行列を投影するとき、グループ順がQ4_K→Q6_K→Q5_KまたはQ5_K→Q6_Kになる場合は、Q6_Kを先頭に置き1回で処理する。単独のQ6_Kは従来の計算方法を使う。起動指定の追加は不要。
- 32,768位置以降、全履歴の非圧縮KVを読む幅1〜16のAttentionで、空区間の判定を末尾にまとめる。GGUFのDFlash2で1系列を温度0で照合するときは、履歴が長いほど後続の候補を検証する時間を大きく見積もる。上限は従来の15候補。起動指定の追加は不要。
- GGUFのDFlash2で32,768位置以降、温度0の1系列を照合するときは、先頭の別候補とその続きを同時に検証する。候補列の確率と履歴長に応じた処理時間から、1秒あたりに確定できるトークン数が最大と見込まれる幅を選ぶ。確定済みの1行を含めて最大16行。生成の残りが8トークン以下のときは最大8行。共通の履歴は8行ずつまとめて読み、分岐を含む末尾は経路ごとに並列処理する。本体が選んだ経路だけをKVキャッシュに残す。上の起動例で試すには、最終行を `--context 133760 --think off --temperature 0` に変更する。

## 確認

テストを有効にした構成で以下を実行する。各GGUFで `MODEL` を設定する。GGUFのGPUテストでは分岐ごとのスコアと採用後の続きを逐次生成と比較する。トークナイザーのテストでは拡張が同梱する64例の期待IDと復号結果を照合し、異なる語彙を持つ小さな `llama4` テストファイルの拒否も確認する。

```bash
cmake --build "$BUILD" --parallel 4 --target muse_glimmer_gguf_test \
  muse_glimmer_tokenizer_test muse_glimmer_gguf_gpu_test muse_glimmer_executor_test \
  muse_glimmer_attention_test muse_glimmer_draft_policy_test \
  muse_glimmer_drafter_test muse_glimmer_session_test
MUSE_GLIMMER_GGUF="$MODEL" ctest --test-dir "$BUILD" --output-on-failure \
  -R '^muse_glimmer\.(gguf|tokenizer|gguf_gpu|executor|attention|draft_policy|drafter|session)$'
```

[測定条件と比較結果](../../docs/internal/reviews/v0450/optimization.ja.md) · [DFlash2の処理別比較と128Kの実測](../../docs/reports/v0.45/benchmarks/glimmer-decode-20261226/README.md) · [FFNの高速化と実測](../../docs/reports/v0.45/benchmarks/glimmer-ffn-20261226/README.md) · [長文AttentionとDFlash2](../../docs/reports/v0.45/benchmarks/glimmer-long-20261226/README.md) · [共通の投影と混合形式の一括処理](../../docs/reports/v0.45/benchmarks/glimmer-projections-20261226/README.md) · [先頭候補の分析と別候補の照合](../../docs/reports/v0.45/benchmarks/glimmer-first-20261227/README.md) · [多段照合と128K通常文の実測](../../docs/reports/v0.45/benchmarks/glimmer-tree-20261227/README.md) · [Glimmer 1.5 CHiPSの128K通常文とDFlash2の追加検証](../../docs/reports/v0.45/benchmarks/glimmer-five-20261227/README.md)

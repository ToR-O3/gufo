# NemoSand 外部版（Gufo v0.45、Linux / gfx1151）

ToR-O3/gufo v0.45（`f45028fe`）とNemoSand v0.2.1を組み合わせた実験用モジュール。
[標準の NemoChonk](../../docs/models/nemochonk-nano.md) と同名の `nemochonk_nano` を専用ストアで使う。
通常イメージ、標準ソース、共通API、Qwen、Orca、拡張ロックは変更しない。

[v0.45の動作検証](../../docs/internal/models/nemochonk-nano/nemosand/V045.ja.md) と [v0.44の記録・設計](../../docs/internal/models/nemochonk-nano/nemosand/README.md) を参照。
[NemoSandの原ライセンス](LICENSE.NemoSand) とモデル・アダプタの配布条件は個別に確認する。
データを取得したり、サーバーを起動したりする処理は組み立て・CPU試験に含まれない。

## 実装の所在

| 対象 | 仕組み |
|---|---|
| [固定した版](upstream.lock) と [組み立て](tools/assemble.py) | Gitの固定コミットからモデルツリーを取り出し、自己参照のインクルードとCMakeの参照先を外部用に変える。HIPオプションは個別の条件式に分け、外部ターゲットの検査に通す。標準との比較用に、これだけを施した版も生成できる。 |
| [標準からの差分](patches/nemochonk.patch) | 外部コピーの登録、ビルド定義、ランナー、エンジン、投機生成を接続。データを読み込むときだけ `--nemosand-config` を渡す。 |
| [温度](nemosand/temperature_sampler.hpp) | ToR-O3の起動既定とリクエスト指定を使用。回答温度で開始し、ID 34の次から思考、ID 35の次から回答。再思考時も残り予算を維持。提案・本体検証・確定履歴を分離し、未採択の区間を確定側へ持ち込まない。 |
| [入力窓と行番号](nemosand/rows.hpp)・[語彙](nemosand/vocab.cpp) | 最大8トークンを再分割し、直近4 IDから2〜4-gramを各8行取得。Q8_0表を読み取り専用でマップし、[表の先読みを抑制](../../docs/reports/v0.45/benchmarks/nemosand-readahead-20261228/README.md)。[必要な行を並列に読み込み](../../docs/reports/v0.45/benchmarks/nemosand-gather-20261229/README.md)、FP32で最大131,072行を再利用する。同じキャッシュ位置の順を保って空いたスレッドへ振り分ける。推定ミスが4行以下なら直列で読み、要求が96行以下でミスが多い場合は推定ミス1行につき1本を割り当てる。 |
| [残差への加算](nemosand/engram.hpp) | ブロック1直前で M4-Sparse の slot 0 を適用。24行×256値を射影し、ゲートを通った分をストリーム2に加える。既存のQ8演算でK2とVだけを求める。発火した行だけを、直前のブロックと同じ `HcReadRegs` に通す。 |
| [履歴の保全](patches/reassign.patch)・[転送単位](patches/chunk.patch) | 転送枠を予約したサーバーで最大16件ずつ保全。連続する2,048行をまとめる。以前の256行版とは識別子が異なるため、旧チェックポイントは再利用しない。 |
| [生成中の読み込み](patches/overlap.patch) | 単独の生成と照合では、最初のブロックの実行と必要な行の取得を重ねる。読み込み後の注入位置は同じ。[128Kでの比較](../../docs/reports/v0.45/benchmarks/nemosand-gather-20261229/four.ja.md)を参照。 |
| [設定と履歴](nemosand/settings.hpp) | 入力行の直前の確定履歴から強さ `alpha` と閾値 `tau` を選択。通常入力は親の値。制御行には注入しない。分割、並列レーン、木の別枝、復元を区別。資産と有効な注入条件をキャッシュ識別に含める。 |

[NemoSandの参照版](https://github.com/RNA4219/NemoSand/tree/7a3903452055d2e687830d4bf6d5c79ad57c23a6) を基にした移植。
温度切り替えとEngramは独立で、どちらも指定を省けば無効。
`alpha=0` はその区間の行参照・演算を省く。表自体を開かない試験では設定ファイルを外す。
[NemoSand v0.2.1](https://github.com/RNA4219/NemoSand/blob/7a3903452055d2e687830d4bf6d5c79ad57c23a6/CHANGELOG.md) に合わせ、8トークンの窓がUTF-8の途中から始まったら先頭の継続バイトを除く。末尾が未完成またはRFC 3629の範囲外なら、その位置の参照を見送る。次の位置は元のバイトから組み直す。KV識別子は `nemosand:v3`。制御トークンで窓を区切る方式（上流のmode 0）を使う。

アダプタは全体のハッシュ、長さ、有限値を検査し、後半6,144行だけを同じ順序で量子化・転送する。256位置ごとの作業領域を含む追加GPU領域は、構造体の寸法で97.54 MiBから51.79 MiBへ減る。45.75 MiBは計算値で、実メモリ量や速度は未測定。

## 思考強度を切り替える前の履歴準備

NemoChonkは最初のユーザー文の前に思考強度を埋め込む。別の強度で作った履歴には切り替えられない。切り替え先で同じ長文を何度も使い、後続の要求で履歴を保存しない場合は、先にその強度の履歴を一度作っておける。

[prepare_effort.py](tools/prepare_effort.py) は、起動済みのローカルNemoSandサーバーに1トークンの要求を1回送る。共通部分の最後のユーザー発言までを含むチャット要求をJSONで用意する。モデル名、システム文、ツール、出力形式は実際の会話とそろえる。次は専用サーバーがポート18085で動作している場合の例。

```sh
python3 external/gufo-nemosand/tools/prepare_effort.py history.json --effort high --port 18085
```

- `low`、`high`、`max` から切り替え先を指定する。元のファイルは書き換えない。準備用の要求は `cache_capture: true`、`cache_persist: false`。履歴の保存を禁止したファイルは受け付けない。
- 初回は履歴の全計算に時間がかかる。戻り値の `captures` は保存件数で、後続の再利用は実際の応答の `usage.cached_tokens` で確認する。容量不足や再起動で履歴は失われる。準備時の生成結果を会話に加える必要はない。
- 強度が一定の会話や通常の自動保存で再利用できる会話では、別途準備する必要はない。思考強度の置き換えや全強度の自動作成は行わない。

## 起動を伴わない再確認

このディレクトリで実行する。固定したGitオブジェクト、Python 3.11以降、Bash、flock、G++（C++20とサンプラー試験用C++23）、CMake 3.27以上、ICU開発用ヘッダーとライブラリ、RustとCargo（確認版1.92.0）が必要。サンプラー試験はGufoの `Cargo.lock` に従う。初回はCargoの依存取得が必要。

```sh
python3 tools/assemble.py --base
python3 tools/assemble.py
python3 tools/prepare_assets.py examples/common.json --check-config
python3 tools/prepare_assets.py examples/phase.json --check-config
for v in base module; do
  cmake -S tests/cmake -B "build/check-$v" -DGUFO_EXTENSION_DIRS="$PWD/build/$v"
done
bash tests/run_cpu.sh
bash tests/run_gate_compare.sh
bash tests/run_sampler.sh
python3 tests/host_syntax.py
```

`build/base` と `build/module` は再生成される。変更を残すには `nemosand/` またはパッチを編集する。
`run_gate_compare.sh` は [旧版の比較用ヘッダー](tests/reference/projection_math.hpp)（`eb8ce1ed` からそのまま保存）を使用する。CPU構文検査はGufoの試験用HIP宣言を補って使う。HIPコンパイラーによるコード生成・リンクは含まない。
[確認記録と実機手順](tests/README.md) に合否を分けて記載した。

## 実機試験用の資産と設定

1. [本体2分割](https://huggingface.co/unsloth/NemoChonk-Nano-95B-A7B-Preview-GGUF/tree/25d0e9572ce7fec24a70273d1b1e745f5f052290/UD-Q4_K_XL) は標準版と共通。両方を `upstream.lock` のSHA-256と照合する。起動時に指定するのは先頭ファイル。
2. [DeepSeekのQ8_0表](https://huggingface.co/unsloth/DeepSeek-V4.1-Flash-1214-GGUF/tree/d84dcdef7b153330554f89c54070152486b12b8f/engram) と[語彙を含む先頭シャード](https://huggingface.co/unsloth/DeepSeek-V4.1-Flash-1214-GGUF/tree/d84dcdef7b153330554f89c54070152486b12b8f/UD-IQ2_XXS) を用意する。語彙用は `00001-of-00006` だけでよい。
3. [M4-Sparse v0.1.0](https://github.com/RNA4219/NemoSand/releases/tag/v0.1.0) の原本を保存。設定の `adapter_dir` 直下に `ds41_engram_meta.json`、`ds41_token_map.bin`、`adapter_m4mx_slot0_kv_f16.bin`、`adapter_m4mx_slot0_gate_f32.bin` を置く。新規取得は計約262.43 GB。展開領域、MTP、画像用モデルは別途必要。
4. [共通設定](examples/common.json) または[区間別設定](examples/phase.json) を検証用設定領域にコピーする。次の例はホストの `$MODELS` が検証環境で `/models` に見える場合。

```sh
python3 tools/prepare_assets.py "$CONFIG/phase.json" --models "$MODELS" \
  --archive "$MODELS/NemoSand/nemosand-m4-sparse-adapter-v0.1.0.tar.gz"
```

この処理は表全体を読み、原本・展開済みファイル・語彙を照合し、設定の隣に `phase.json.assets.json` を出力する。検証済みの範囲でのみ設定と証跡を一緒に読み取り専用で配置する。共通設定にも対応する証跡が必要。
起動時は大きな表の再ハッシュを避け、固定ハッシュの記録、名前、サイズ、更新時刻、テンソル情報を照合する。更新時刻とサイズを保った差し替えは検出できない。資産を入れ替えた場合は再照合する。

`all` は全区間、`shuffled` は同じバケット内でのシャッフル対照（整数の `shuffle_seed` が必要）。
`prefill` は入力処理に限る評価用で、接頭辞再利用を無効にし、ディスクキャッシュ指定を拒否する。
WSLで設定ファイルを指定したときの自動判定には、本体・MTP・画像用モデルに加えて射影の容量を含める。ゲストの空きだけでは不足するときは、GPUの空きからゲストRAM総量を差し引いた値も調べる。[実機での起動例と結果](../../docs/internal/models/nemochonk-nano/nemosand/V045.ja.md)を参照。試験値は常用値に未採用。

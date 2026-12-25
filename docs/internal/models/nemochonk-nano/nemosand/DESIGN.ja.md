# GufoでUnsloth版NemoChonkにNemoSandを組み込む設計

初版 2026-12-22 · 凍結版 2026-12-26 JST · ToR-O3/gufo v0.44 `7f0edcfe9440da9c406179520fe46da5b72306fc` · Linux / Docker / ROCm / AMD Strix Halo `gfx1151`

**NemoSandを動かすには、NemoChonkのモデル拡張を改修する。** 標準版にEngramのQ8_0ファイルを渡すだけでは動かない。語彙変換、表の参照、学習済みアダプタによる残差への加算、生成と復元の制御を外部版 `nemochonk_nano` に実装する。今回の調査では、ToR-O3版Gufoの共通処理・公開API・Qwen・Orca・`extensions.lock` に追加変更を要する箇所は見つかっていない。

**凍結時点の到達範囲**　[外部版の実装](../../../../../external/gufo-nemosand/README.md)と[CPU試験](../../../../../external/gufo-nemosand/tests/README.md)を保存した。実機ではEngramを外して標準版との比較、温度、MTP、並列、復元を検査した。再思考時に終了記号が本文に残る場合がある。注入の数値、品質、速度は未検証。以下では設計上の要件と比較方法を示す。実施状況は[実機記録](RESULTS.ja.md)と[再開手順](README.md)を参照。

**外部拡張には、思考・回答の温度切り替えとEngramの思考・回答別制御を両方実装する。** 思考中と回答中で、それぞれ温度、知識を加える強さ（`alpha`）、閾値（`tau`）を指定できるようにする。どちらも既定OFFとし、実機での比較を基に常用する機能と設定値を決める。

目的は、事実問題の正答数を増やし、長考による出力上限到達や待ち時間を減らせるかを、普段のUnsloth版で判断できるようにすること。**利用者がいつものクライアントをそのまま使え、無効時には従来の生成へ戻せること**も受け入れ条件に含める。

| 判断項目 | 結論 |
|---|---|
| 受け側 | Unsloth `NemoChonk-Nano-95B-A7B-Preview-GGUF:UD-Q4_K_XL`。現行の2分割GGUFを使う |
| 追加するデータ | DeepSeek-V4.1-Flash-1214のQ8_0 Engram表、語彙、学習済みM4-Sparseアダプタ。DeepSeekの推論エンジンや別サーバーは起動しない |
| 初期構成 | 固定温度1.0、Engramなし。設定ファイルを指定するとブロック1、残差ストリーム2（0始まり）へ注入。区間別制御を有効にするまでは全区間で共通の強さと閾値を使う |
| 変更範囲 | 外部モジュールの中でNemoChonkの起動、通常生成・MTPの温度選択、入力準備、ブロック境界、履歴復元、キャッシュ識別を接続。Qwen系、Orca、共通サンプラー、スケジューラは対象外 |
| 実装と検証の順序 | 標準版の外部化 → 温度のみ → Engram全区間共通 → 併用 → Engram区間別。比較条件は第8.2節。各段階で単独生成を先に確認し、該当するMTP・並列・復元を確認する |
| 検証範囲 | SDKビルド、登録、ロードとEngram無効時の動作を確認。実際の表・語彙・学習済みアダプタを組み合わせる試験は保留 |

## 1. 何が変わるか

例えば「日本の首都は」と入力したとき、各位置でその時点までの短い文字列をDeepSeekの語彙で読み直す。直近の組み合わせから表の24行を選び、その数値をNemoChonk向けに変換する。学習済みのゲートが現在の文脈に合うと判断した分だけ、NemoChonk内部の状態に加える。表が返すのは数値ベクトルで、回答文や次のトークンの指定は含まれない。次のトークンは引き続きGufoの通常の生成処理が選ぶ。

```mermaid
flowchart TD
    A["通常のリクエスト"] --> B["NemoChonkの<br/>入力トークン"]
    B --> C["埋め込みと<br/>ブロック0"]
    B --> D["各位置までの<br/>最大8トークン"]
    D --> E["DeepSeekで再分割<br/>2〜4-gram"]
    E --> F["SSD上のEngram<br/>24行を参照"]
    F --> G["M4-Sparse<br/>キーと値へ射影"]
    C --> H["残差ストリーム2<br/>ゲートを計算"]
    G --> H
    H --> I["加算後に入力を再計算<br/>ブロック1以降"]
    I --> J["既存の生成処理"]
```

### 作者の結果をどう扱うか

[NemoSandの公表結果](https://github.com/RNA4219/NemoSand/tree/8daeed473b134b5d449faa974084494052331878#readme)は、ggml-org版、パッチ適用済みllama.cpp、DGX Sparkでの結果。AAII-128では各分野32問、思考を2,048トークンの予算で打ち切って回答させている。

| 作者の条件 | 正答 | 平均生成トークン数 | 正解1件あたりの総処理時間 |
|---|---:|---:|---:|
| 追加なし | 60/128 | 1,294.7 | 123.5秒 |
| 行番号をシャッフル | 64/128 | 1,321.9 | 136.5秒 |
| Prefillのみ | 67/128 | 1,262.2 | 117.8秒 |
| PrefillとDecode | 71/128 | 1,250.6 | 116.9秒 |

全区間適用で平均生成長は約3.4%減、思考の強制終了は58件から52件へ減った。一方、AA-Omniscienceの32問では6正解から5正解に減った。通常版との対応あり比較は作者報告で `p=0.0074`、シャッフル条件との比較は `p=0.0923`。長考の減少、知識の寄与、1トークンの計算コストは別々に検証する。平均生成長には最終回答も含まれる。

作者と同じ実験を再現する場合は、同じggml-org版、問題、テンプレート、予算制御と参照ランタイムを用意する。本設計の主試験は **Unsloth版を固定したGufo内の比較** とする。公開リポジトリには第三者の問題本文が含まれないため、利用できる問題と版を明記する。

## 2. Gufo本体と外部拡張の分担

公式 `v0.44.0` とToR-O3版 `7f0edcfe` の `src/models/nemochonk_nano/` は差分0ファイル。[モデル登録](https://github.com/ToR-O3/gufo/blob/7f0edcfe9440da9c406179520fe46da5b72306fc/src/models/nemochonk_nano/extension.json#L8)は `depends: []` で、[ビルド定義](https://github.com/ToR-O3/gufo/blob/7f0edcfe9440da9c406179520fe46da5b72306fc/src/models/nemochonk_nano/extension.cmake#L74)は同じモデルのコード、拡張SDK、HIPなどを使う。標準版が `Engine::Block` の途中で残差を書き換える入口を別の拡張に公開していないため、Orcaの演算差し替えとは構成が異なる。標準のモデル拡張一式を外部で組み立て、必要な差分だけを保守する。

| 方式 | 判断 | 理由 |
|---|---|---|
| 同名の外部モジュール | **採用方針** | 標準版を含まないホストには追加する。含むホストでだけ `--replace-builtin` を使う。比較用の標準外部版とNemoSand版は別ストアで管理する |
| 標準版と別名の拡張を追加 | 見送り | 同じ `gguf:nemochonk`、モデルID、提供者が競合する。別名登録だけでは途中の残差にも届かない |
| 共通エンジンに任意層のフックを追加 | 見送り | 他モデルや公開APIの追従作業が増える。今回必要なのはNemoChonk固有の一か所 |
| 専用の検証イメージを作る | SDKが一致しない場合 | 同じToR-O3のソースとビルド条件からGufoとSDKを一緒に用意する。既存イメージを上書きしない。外部化が成立しない場合は不足するAPIや依存を特定して方針を再検討する |

### 2.1 外部で保守するもの

[外部版](../../../../../external/gufo-nemosand/README.md)の配置を以下に示す。標準外部版と改修外部版は同じ固定ツリーから組み立てる。

```text
external/gufo-nemosand/
  upstream.lock                 Gufo、NemoSand、アダプタ、入力資産の版と照合値
  tools/assemble.py             固定版のNemoChonkと下記差分からモジュールを組み立てる
  tools/prepare_assets.py       語彙、表、アダプタを照合し、指定した設定ファイルの隣に照合記録を出力
  patches/                      登録、起動、推論、復元に必要な差分
  nemosand/                     語彙変換、行参照、射影、ゲート、統計
  tests/                        参照データ、単体試験、統合試験
  build/module/                 生成物。ここにextension.jsonとextension.cmakeを置く
```

- 固定コミットの `src/models/nemochonk_nano/` だけをビルド時に展開する。元ファイルとパッチの対応を確認し、版がずれたら自動で当て直さず差分を確認する。上流ソースの複製を継続編集しない。
- 拡張名 `nemochonk_nano`、提供者 `nemochonk-nano`、モデルID `nemochonk-nano-95b-a7b-q4`、GGUFのキー、ツール方言、既存の登録関数を維持する。機能を含むモジュールの版とパッチ識別子を出力する。`depends` は空のままにする。
- 標準の `extension.cmake` は `PROJECT_SOURCE_DIR` と `src/models/nemochonk_nano/...` を参照する。組み立て時に自分のモデル内のインクルードだけを拡張ルート相対にそろえ、`GUFO_EXTENSION_BUILD_ROOT` を使う。Gufo本体のソースディレクトリを外部モジュールの検索パスへ渡さない。
- [SDKのモジュール規則](https://github.com/gufo-org/gufo/blob/v0.44.0/docs/internal/extension-build.md#modules)に従い、公開ヘッダーと `gufo_ext_*`、既存のHIP依存を使う。`gufo_nemochonk_nano_hip` にゲート演算を追加し、演算順を変える `-ffast-math` は使わない。別の内蔵拡張の非公開ターゲットにリンクしない。
- 試験用ツールと実行モジュールの対象を分け、同じ生成ソースとフラグで照合する。Gufo更新時はコンパイラ、ROCm、SDK、拡張API、モジュールのビルドIDをそろえて再ビルドする。

### 2.2 v0.44で確認した範囲と変更の境界

| 対象 | そのまま使える仕組み | 外部版で引き受ける作業 |
|---|---|---|
| モデルと入出力 | Unsloth 2分割、Q8_0・MXFP4、画像、ツールの標準処理 | 標準処理を維持し、画像範囲と制御IDを履歴の境界として扱う |
| 起動と通常クライアント | 拡張側のオプション登録、ToR-O3の思考温度の起動既定とChat Completionsの上書き | `--nemosand-config` の宣言・検査、対応するランナーの能力宣言。追加指定なしのクライアントでも起動既定を反映する |
| Engram | GGUFのメモリ読み込み、読み取り専用マップ、モデル内のQ8演算 | 語彙の再分割、24行の選択、復号、射影とゲート、ブロック1直前の加算とHC再計算 |
| 区間別制御とMTP | サンプラーの抽選・履歴操作、単独・並列の生成をモデルが担当できるAPI | 再思考、予算、位置別の候補提案と本体検証、分岐・棄却・補正。ここが最大の改修箇所 |
| キャッシュと中断 | ホスト側の再利用可否判定、接頭辞の受け渡し、既存の中断通知 | 確定履歴と区間の復元、資産・設定の識別、未確定の状態を破棄する処理 |

**適用先はToR-O3版。** 公式タグ単体には同じ `--thinking-temperature` と `thinking_temperature` の配線がない。ToR-O3の[既存の温度指定の契約](https://github.com/ToR-O3/gufo/blob/7f0edcfe9440da9c406179520fe46da5b72306fc/include/gufo/ext/changes/0.3/thinking-temperature.md)を使う。Engramの強さと閾値は起動時に固定する。HTTP要求ごとの独自設定、全モデル共通の残差書き換え、厳格なJSON出力の途中での再思考まで求める場合は、共通処理と公開APIへの影響を別途検討する。

Gufoのソースへの参照はマージ後の `7f0edcfe` に固定した。外部版のファイルはこのブランチを参照する。

## 3. 準備するファイルと照合方法

### 3.1 入手先

Gufoの[標準モデルロック](https://github.com/gufo-org/gufo/blob/v0.44.0/src/models/nemochonk_nano/models.lock.json)、配布API、NemoSandの[起動スクリプト](https://github.com/RNA4219/NemoSand/blob/8daeed473b134b5d449faa974084494052331878/deploy/run_nemosand_server.sh)を基準とする。GGUFを結合・上書きせず、モデル領域は読み取り専用でマウントする。

| 役割 | 固定する配布物 | ファイルサイズ |
|---|---|---:|
| 受け側の本体 | [Unsloth UD-Q4_K_XL](https://huggingface.co/unsloth/NemoChonk-Nano-95B-A7B-Preview-GGUF/tree/25d0e9572ce7fec24a70273d1b1e745f5f052290/UD-Q4_K_XL) の `00001-of-00002` と `00002-of-00002` | 合計53,382,844,864 B |
| 外部の表 | [DeepSeek-V4.1-Flash-1214のengramディレクトリ](https://huggingface.co/unsloth/DeepSeek-V4.1-Flash-1214-GGUF/tree/d84dcdef7b153330554f89c54070152486b12b8f/engram) の `DeepSeek-V4.1-Flash-1214-engram-Q8_0.gguf_file` | 208,902,215,392 B |
| 再トークン化用の語彙 | [同じ版のUD-IQ2_XXS](https://huggingface.co/unsloth/DeepSeek-V4.1-Flash-1214-GGUF/tree/d84dcdef7b153330554f89c54070152486b12b8f/UD-IQ2_XXS) の `DeepSeek-V4.1-Flash-1214-UD-IQ2_XXS-00001-of-00006.gguf` のみ | 5,782,365 B |
| 学習済みアダプタ | [NemoSand v0.1.0](https://github.com/RNA4219/NemoSand/releases/tag/v0.1.0) の `nemosand-m4-sparse-adapter-v0.1.0.tar.gz` と `SHA256SUMS.txt` | 圧縮時139,643,490 B |
| MTP・画像の追加試験 | 本体と同じ版の `mtp-NemoChonk-Nano-95B-A7B-Preview-Q8_0.gguf` と `mmproj-BF16.gguf` | 初回テキスト試験では不要 |

本体も含めて新規取得する場合、上の必須4項目は圧縮状態のアダプタを含め約262.43 GB。展開先、キャッシュ、検証用ビルドの領域は別に必要。本体を持っていればハッシュを照合して再利用する。

**Unsloth版を選ぶ根拠**。先に確認した本体のGGUFヘッダーでは、両版とも1,048テンソルのうちexpertの56個がMXFP4、394個がQ8_0。異なる80個はHC mixとindexerの格納型で、Gufoの[重みバインド](https://github.com/gufo-org/gufo/blob/v0.44.0/src/models/nemochonk_nano/nemochonk_weights.cpp#L68-L90)はUnslothのFP32を受け付ける。UnslothでMXFP4対応を作り直す必要はない。重みの全値の一致やテンプレートの同一性は仮定しない。アダプタがUnslothでも同じ効果を出すかは試験で判定する。

### 3.2 照合値と確認範囲

```text
SHA-256                                                         対象
acaa1922b5c5ec587179a7781ae1d144a985b7929406e9a21c4d59dc0a594c8d  NemoChonk 1/2
c874ab8b2eac25887ac94889ef1bf966f91945e35f107f020d1f1b84b94ff5c4  NemoChonk 2/2
680e0703d38e42d4f9c5eba5fc73b2e49e0789105a59a2b7357c900913c36e24  Engram Q8_0
a8c9b1b8f47f2fbc3075988a8018fc18a65bb927c86aad9315143db7c36544d0  DeepSeek 語彙シャード
db99b7a94f09687c2f3c0e9f8da56fc1c5d070f1219690b7249ee62328998ff5  M4-Sparse 圧縮ファイル
```

本体の値はGufoのロック、Engramと語彙の値はHugging FaceのLFS情報、アダプタの値はGitHub Releaseの公開情報による。初版の調査でファイル全体をメモリ上で読んでSHA-256まで照合したのは語彙シャード。テンソル0件、語彙129,280件、マージ127,741件、`tokenizer.ggml.pre=joyai-llm`、`deepseek41.engram.token_map` は符号付き32ビット129,280件だった。

`tools/prepare_assets.py` で初回準備時に全体を検証する。起動時は照合記録とファイル名、サイズ、更新時刻、テンソル情報を使い、209 GBの再読み込みを避ける。サイズと更新時刻を維持した差し替えは検出できない。資産は検証後に読み取り専用で配置し、差し替え時には必ず再照合する。

| アダプタ内の想定ファイル | 読み込み時に照合する内容 |
|---|---|
| `ds41_engram_meta.json` | [公開メタデータ](https://github.com/RNA4219/NemoSand/blob/8daeed473b134b5d449faa974084494052331878/results/wave1/ds41_engram_meta.json)の寸法、列ごとの範囲、乗数、PAD、テーブルの位置。64 bit整数を浮動小数に通さない |
| `ds41_token_map.bin` | little-endianの符号付き64 bit × 129,280。語彙GGUFの32 bit配列を符号拡張して全要素を比較する。生バイトの比較はしない |
| `adapter_m4mx_slot0_kv_f16.bin` | 出力12,288行 × 入力6,144列、FP16、150,994,944 B。行の先頭から順に3本のキー、共通の値 |
| `adapter_m4mx_slot0_gate_f32.bin` | 3行 × 3,072列、FP32、36,864 B |

上表は公開スクリプトと[パッチのローダー](https://github.com/RNA4219/NemoSand/blob/8daeed473b134b5d449faa974084494052331878/patches/llama_cpp_b13522/nemochonk.cpp.diff#L927-L1004)から求めた仕様。配布アーカイブの展開後に照合する。`ds41_engram_meta.json` に含まれるDeepSeek本来の5,120次元・4ストリームの重み情報は使わない。NemoChonkの3,072次元・3ストリームに合わせた学習済みアダプタを使う。

## 4. 起動と無効化

### 4.1 検証用コンテナに隔離する

**検証対象を確認する。** 拡張API `0.3.129` で `qwen`、`qwen38_flash_next`、`qwen4_35b_a3b`、`qwen4_routed_iq4` の4拡張を組み込んだホストと、さらに `nemochonk_nano` を組み込んだホストを用意した。標準外部版と改修外部版の両方をビルドし、[登録とロードを確認した](RESULTS.ja.md)。

**SDKを合わせる。** ホストとSDKを同じソース・ビルド条件で用意する。[SDKの探索処理](https://github.com/ToR-O3/gufo/blob/7f0edcfe9440da9c406179520fe46da5b72306fc/src/ext/extension_manager/src/sdk.rs#L24)は `GUFO_SDK_DIR` または規定位置の `sdk.json` を読み、ホストのビルドIDと照合する。[ビルドID](https://github.com/ToR-O3/gufo/blob/7f0edcfe9440da9c406179520fe46da5b72306fc/cmake/GufoExtension.cmake#L1752)には公開ヘッダー、コンパイラー、ROCm、GPU対象とフラグも反映される。API番号だけで流用を決めない。対応するSDKとツールを別途供給できなければ、同じビルドでホストとSDKを作る。

[インストーラーの判定](https://github.com/ToR-O3/gufo/blob/7f0edcfe9440da9c406179520fe46da5b72306fc/src/ext/extension_manager/src/command/install.rs#L79)に従い、実際に使うホストの組み込み一覧で手順を選ぶ。

| ホスト | 導入方法 | 比較と切り戻し |
|---|---|---|
| NemoChonk未内蔵 | 通常の `gufo extension install`。`--replace-builtin` を付けると拒否される | 標準外部版を `/var/lib/gufo-nemochonk-base/extensions`、改修版を `/var/lib/gufo-nemosand/extensions` に分離。同じ実行ファイルでストアを切り替える |
| 標準NemoChonk内蔵の検証ホスト | 同名の外部版を導入する場合だけ `--replace-builtin` を付ける | 標準版との比較には外部版の入っていない専用ストアを使う |

以下は**未内蔵ホスト**の検証用コンテナで改修版を登録する例。標準外部版は同じ手順で、ストアと入力ソースを標準版用に替える。`/models` はWSLの `$MODELS`、`/src/nemosand-module` は組み立て済み外部ソース、`/config` は設定を読み取り専用でマウントする。ストアは検証専用の書き込み可能なボリュームとする。導入と起動で同じビルドのGufoと同じストアを使い、通常版のストア・キャッシュ・ポートは共有しない。

```sh
export GUFO_EXTENSIONS_DIR=/var/lib/gufo-nemosand/extensions
gufo extension install /src/nemosand-module --yes
gufo extension list
gufo diagnose --section extensions --json
```

[登録処理](https://github.com/ToR-O3/gufo/blob/7f0edcfe9440da9c406179520fe46da5b72306fc/src/ext/extension_host/extension_modules.cpp#L302)は不適合なモジュールをスキップすることがある。外部版は `nemochonk_nano` が1件だけ、出所が `module:` で、期待する版・提供者が選ばれたことを確認する。モデルを動かす段階では資産識別子、選択モード、実際の処理行数も照合する。既に動いているサーバーにはストア変更が反映されない。

### 4.2 Engram用に追加する起動オプション

外部版の `extension.json` に `--nemosand-config` を `path` 型で登録する。対象は `nemochonk-nano` の `serve`、`prompt`、`bench`。`CreateNemoChonkTextRunner` で `ext::FindOption<std::string>` と `options.provider_options` から取得する。[公式のオプション仕様](https://github.com/gufo-org/gufo/blob/v0.44.0/docs/extension-api.md#options)を使い、共通CLIやHTTPのリクエスト形式は変えない。

設定ファイルの例。設定の隣に `nemosand.json.assets.json` を置く。パスはコンテナ内で解決する。実データを用いた起動は未検証。

```json
{
  "version": 1,
  "mode": "all",
  "engram": "/models/NemoSand/DeepSeek-V4.1-Flash-1214-engram-Q8_0.gguf_file",
  "vocab": "/models/NemoSand/DeepSeek-V4.1-Flash-1214-UD-IQ2_XXS-00001-of-00006.gguf",
  "adapter_dir": "/models/NemoSand/nemosand-m4-sparse-adapter-v0.1.0",
  "alpha": 0.80,
  "tau": 0.05,
  "phase": { "enabled": false }
}
```

```sh
export GUFO_EXTENSIONS_DIR=/var/lib/gufo-nemosand/extensions
gufo serve --host 0.0.0.0 --port 18085 llm \
  --model /models/NemoChonk/UD-Q4_K_XL/NemoChonk-Nano-95B-A7B-Preview-UD-Q4_K_XL-00001-of-00002.gguf \
  --context 32768 --sessions 1 --speculative off \
  --nemosand-config /config/nemosand.json
```

`32768`、1セッション、コンテナ内ポート `18085` は初回確認用の例。Dockerのホスト側は空いている検証用ポートをループバックへ限定して割り当てる。通常運用の推奨値や容量の実測を表す数値ではない。

| 入力 | 動作 |
|---|---|
| `--nemosand-config` 省略 | EngramをOFFにし、表・語彙・アダプタを開かず、Engram用の領域を確保せず、元のキャッシュ識別を維持。温度切り替えは独立して指定できる |
| `mode=all` | 実運用候補。Prefillと本体のDecode・Verifyに適用 |
| `mode=prefill` | 評価専用。依頼の入力部分だけに適用。生成履歴の再利用に制約があるため独立した接頭辞キャッシュを切った試験に限定 |
| `mode=shuffled` | 評価専用。各列の範囲内で参照行を入れ替える。固定した `shuffle_seed` を必須とし、版と値を記録 |
| 実効 `alpha=0` | その行の表参照、射影、加算を省略する。区間別制御OFFで親が0なら全行を省略。資産を開かない完全OFFは設定ファイル指定を外す |
| 有効指定時に資産不足・型不一致・未知の設定・非有限値 | 対象ファイル、項目、期待値、実値を示して起動を中止。処理途中のI/OやGPU失敗はその要求を失敗扱いとし、壊れた状態を再利用しない |

設定変更時は新しいプロセスで読み直す。機能OFFの試験は改修版で `--nemosand-config` と `--thinking-temperature` を外し、要求にも `thinking_temperature` を付けずに行う。完全に戻すときは第4.1節の標準外部版ストア、または内蔵版を選ぶ。未内蔵ホストでストアを空にするとNemoChonk自体が使えない。

### 4.3 追加処理の境界

外部版のエンジンが重み、語彙、表のマッピングと行キャッシュを所有する。セッション情報は要求ごとに渡し、グローバルな履歴や実行中に変化する環境変数を作らない。

| 役割 | 入力 | 出力 |
|---|---|---|
| `PrepareRows` | セッションごとの確定履歴、今回の行、論理位置、親行、画像範囲、処理区分 | 物理行ごとの有効マスクと24個の行番号、直前の区間から解決した `alpha / tau` |
| `LookupRows` | 有効マスクと行番号、読み取り専用の表 | 列順を復元した6,144値と元の物理行番号 |
| `Inject` | 同一HIPストリーム、残差、射影重み、ゲート、対象行、行ごとの `alpha / tau` | ストリーム2の更新と、HCを読み直す必要があるかの通知 |

これらは外部モジュール内部の関数案。Gufoの公開ヘッダーに宣言を追加しない。

### 4.4 温度とEngramを独立して切り替える

**既定は切り替えOFF。** ToR-O3 v0.44の既存の `gufo serve llm` とChat Completionsを使う。次の例は外部拡張の対応後に使う設計値で、最適値は未検証。通常のクライアントは追加フィールドを送らずに起動時の設定を使える。

| 操作 | 指定 | 結果 |
|---|---|---|
| サーバーの既定をON | `--thinking-temperature 0.93 --temperature 0.60` | 思考0.93、回答0.60 |
| サーバーの既定をOFF | `--thinking-temperature` を外して再起動。例は `--temperature 1.0` | 全区間1.0。両方省略時はモデル既定の固定1.0 |
| 1件だけON | `{"thinking_temperature":0.93,"temperature":0.60}` | この要求だけ切り替える |
| 1件だけOFF | `{"thinking_temperature":0.60,"temperature":0.60}` | 同値を検出して固定0.60の経路を通す。次の要求には残さない |

サーバー値は各フィールドごとに上書きする。起動時にONなら、要求で `temperature` だけを渡しても思考温度は残る。省略や `null` は既定を解除しない。`--thinking-temperature off` は受け付けない。温度は0〜2の有限値で、0はその区間の貪欲生成。切り替えOFFでも、思考の許可・予算・強制終了は従来どおり機能させる。

**実装境界。** ToR-O3の `include/gufo/ext/changes/0.3/thinking-temperature.md` と `src/serving/text/inference_backend.cpp` の契約に合わせる。対応版の `Descriptor()` だけが `phase_aware_sampling=true` を宣言する。起動・要求の解析、共通サンプラー、公開API、Qwenのコードは変更しない。共通処理は思考を一度閉じると追跡を終えるため、繰り返しの判定は外部拡張が担う。

[サーバー起動時](https://github.com/ToR-O3/gufo/blob/7f0edcfe9440da9c406179520fe46da5b72306fc/src/serving/text/text_serve_launch.cpp#L604)と[要求受付時](https://github.com/ToR-O3/gufo/blob/7f0edcfe9440da9c406179520fe46da5b72306fc/src/serving/text/inference_backend.cpp#L1302)には、対応モデルかどうかの検査がある。標準NemoChonkは能力を宣言していない。共通処理は最初の本文や思考終了で追跡を終えるため、能力宣言だけ追加しても再思考の温度は切り替わらない。温度指定の受け入れ試験は `serve llm` とChat Completionsを使う。`prompt` や `bench` で拡張用パスを渡せることと、同じ温度オプションを使えることは別に確認する。

`SamplerState::config()` は読み取り専用。外部版は、要求の最初の抽選前に解決済みの2温度を退避し、異なるときだけ公開型 `SamplerState` のインスタンスを固定温度ごとに用意する。両方の内部設定から `thinking_temperature` を外し、同じ制約、ペナルティ、初期履歴を使う。抽選するのは選択中の一方だけ。確定IDは両方の履歴・文法へ各1回だけ反映し、切り替え時に `CopyDrawStateFrom` で乱数と保留中の抽選を引き継ぐ。ホストへの確定通知は従来どおり1回。境界ごとの再初期化、二重抽選、読み取り専用設定の書き換えを避ける。固定時は追加の状態を作らない。

同値指定でもホストは区間検出用の無制限の思考予算を作ることがある。[既存の貪欲生成の条件](https://github.com/ToR-O3/gufo/blob/7f0edcfe9440da9c406179520fe46da5b72306fc/src/runtime/sampling/sampling.cpp#L292)には予算なしが含まれる。外部版の固定温度経路では追跡専用の予算だけを取り除き、明示された有限の思考予算や文法制約は残す。特に0と0を指定した際は、同じ条件の固定0と生成結果・木状候補の利用状況を比較する。

第4.2節の起動例はEngramのみ有効。温度も切り替えるには次のように起動する。**温度だけを試す場合は末尾の `--nemosand-config` とファイル名を外す。** 同じ外部モジュールを使ったまま、約209 GBの表を開かずにNemoChonk単体を検証できる。

```sh
export GUFO_EXTENSIONS_DIR=/var/lib/gufo-nemosand/extensions
gufo serve --host 0.0.0.0 --port 18085 llm \
  --model /models/NemoChonk/UD-Q4_K_XL/NemoChonk-Nano-95B-A7B-Preview-UD-Q4_K_XL-00001-of-00002.gguf \
  --context 32768 --sessions 1 --speculative off \
  --thinking-temperature 0.93 --temperature 0.60 \
  --nemosand-config /config/nemosand.json
```

### 4.5 Engramの思考・回答別制御

温度は次のトークンを選ぶ分布を変える。Engramの `alpha` は残差へ加える強さ、`tau` はゲートから差し引く閾値を決める。**温度切り替え、Engram自体、Engramの区間別制御を個別に設定できるようにする。** Engramを使わない場合は区間別の注入も行わない。Engramの設定は起動時に確定し、変更時は再起動する。

| 目的 | Engram設定 | 温度 |
|---|---|---|
| 全部OFF | `--nemosand-config` を外す | 思考温度を省略 |
| 温度だけON | `--nemosand-config` を外す | 思考と回答に別の値 |
| Engramのみ、全区間共通 | `mode=all`、`phase.enabled=false` または `phase` 省略 | 固定 |
| Engramだけ思考・回答別 | `mode=all`、`phase.enabled=true` | 固定 |
| 両方ON | `mode=all`、`phase.enabled=true` | 思考と回答に別の値 |
| 温度だけOFFに戻す | Engramの設定は維持 | 思考温度を省略して再起動、または要求で同値 |
| Engramの区間別制御だけOFFに戻す | `phase.enabled=false`。全区間で親の `alpha / tau` を使う | 変更不要 |

次は第4.2節と同じパスを使い、**思考中だけ注入を止める切り分け用の例**。最適値の提案ではない。回答中と通常の入力には従来の強さを使う。

```json
{
  "version": 1,
  "mode": "all",
  "engram": "/models/NemoSand/DeepSeek-V4.1-Flash-1214-engram-Q8_0.gguf_file",
  "vocab": "/models/NemoSand/DeepSeek-V4.1-Flash-1214-UD-IQ2_XXS-00001-of-00006.gguf",
  "adapter_dir": "/models/NemoSand/nemosand-m4-sparse-adapter-v0.1.0",
  "alpha": 0.80,
  "tau": 0.05,
  "phase": {
    "enabled": true,
    "thinking": { "alpha": 0.00, "tau": 0.05 },
    "answer":   { "alpha": 0.80, "tau": 0.05 }
  }
}
```

- [作者の起動設定](https://github.com/RNA4219/NemoSand/blob/8daeed473b134b5d449faa974084494052331878/deploy/run_nemosand_server.sh#L16-L26)と同じく区間別制御は既定OFF。`phase.enabled` は `NEMOSAND_PHASE_ENABLE`、各組は `ALPHA_THINK / TAU_THINK` と `ALPHA_ANS / TAU_ANS` に対応する。GufoではこのJSONに一本化し、環境変数との二重設定を避ける。
- ON時は双方の `alpha` と `tau` を必須とし、有限の非負値を検査する。OFF時は区間別の値が残っていても計算に使わない。`mode` による適用対象を先に決め、次に各行の区間を選ぶ。区間外は親の値。ある区間の `alpha=0` はその区間の行参照・加算だけを省く。親が0でも有効な上書きがあれば一括で停止しない。
- `phase.enabled` はEngramの計算にだけ作用する。制御を切っても表を使う。表の読み込みと追加メモリまでなくす場合は設定ファイルの指定自体を外す。標準モジュールへ戻すときは `--thinking-temperature` も外す。

## 5. 各トークンで行う計算

基準は [NemoSandのllama.cpp b13522向け実装](https://github.com/RNA4219/NemoSand/blob/8daeed473b134b5d449faa974084494052331878/patches/llama_cpp_b13522/nemochonk.cpp.diff)。初期値は作者の `deploy/run_nemosand_server.sh` に合わせる。`window=8`、`slot=0`、`alpha=0.80`、`tau=0.05`、マスク `[0,0,1]`、WkvはQ8_0。ブロック14のslot 1、滑らかな閾値、思考区間をまたぐ窓は無効。思考・回答別の注入は第4.5節で指定した場合だけ有効にする。Gufoの生成温度は独立して扱う。

### 5.1 NemoChonkの履歴からDeepSeekのIDを得る

1. 対象は**今から本体へ入力するトークンを含めて最大8個**。各行の論理位置を終点とする。例えば通常の並びが `A B C D` のとき、Bの行はCやDを参照できない。まだ選ばれていない次の出力も使わない。
2. [NemoChonkのTokenizer](https://github.com/gufo-org/gufo/blob/v0.44.0/src/models/nemochonk_nano/text/nemochonk_tokenizer.hpp)から `TokenBytes` を取得する。負のID、`id < 1000`、制御トークン、画像埋め込み行を境界にする。現在位置が境界なら `keep=0`。過去に境界があれば、その直後からだけを連結する。Gufoの `IsSpecial` と参照の制御判定が一致するかを検査する。
3. バイト列をDeepSeekの `joyai-llm` 前処理とbyte-level BPEで再分割する。BOS/EOSの自動付与・特殊トークン解釈は両方とも無効。NULを含む長さを保持し、UTF-8の途中で切れた窓を勝手に置換・正規化しない。日本語の分割片、絵文字、改行、空白、数字を参照と照合する。 末尾がUTF-8の途中ならその位置の参照を省く。バイト列は保持し、次の位置では直近8トークンの制限内で組み直す。
4. DeepSeekの末尾4 IDを新しい順に取り、`token_map` で変換する。現在が空または未対応なら `keep=0`。過去側で履歴が尽きるか未対応に当たったら、その位置とさらに古い位置を `token_map[2]` で埋める。空の入力からPADだけの行を作らない。

**語彙読み込みの方針。** 公開の[GGUFリーダー](https://github.com/ToR-O3/gufo/blob/7f0edcfe9440da9c406179520fe46da5b72306fc/src/formats/gguf/cpp/gguf_reader.cpp#L366)の `OpenMemory` に検証済み先頭シャードを渡し、読み込み中は元のバッファを保持する。通常の `OpenFile` は兄弟シャードを探し、`single_file=true` は分割宣言を拒否するため既定の `false` を使う。[Rustのヘッダー解析](https://github.com/ToR-O3/gufo/blob/7f0edcfe9440da9c406179520fe46da5b72306fc/src/formats/gguf/src/header.rs#L686)はテンソル0件の先頭シャードを明示的に受け入れる。この語彙ファイルでの読み込みと全要素の照合は未実施。問題が出たら準備ツールで語彙・マージ・型・マップだけを抽出して元のハッシュと結び付ける。共通GGUFリーダーの分割規則は変えない。

**再分割器の方針**。比較用に、作者のパッチと同じllama.cppで `llama_tokenize(..., false, false)` の出力を採取する。実行時は外部モジュール内で語彙とマージ表を一度読み、DeepSeek専用の前処理とBPEだけを持つ。Gufoの[DeepSeek実装](https://github.com/gufo-org/gufo/blob/v0.44.0/src/models/deepseek41flash/runtime/tokenizer.cpp)は照合対象。非公開の実装に直接リンクしたり、DeepSeek全体を初期化したりしない。再分割が一致しない段階でゲートの調整に進まない。

### 5.2 24個の参照行を決める

参照先は [NemoSandのハッシュ処理](https://github.com/RNA4219/NemoSand/blob/8daeed473b134b5d449faa974084494052331878/patches/llama_cpp_b13522/nemochonk.cpp.diff#L351-L394)。`t[0]` は現在のDeepSeek側IDを変換した値。積は符号なし64 bitで下位64 bitを使う。`M`、`size`、`offset` はメタデータのslot 0に対応する先頭4個、24個、24個を使う。

```text
h = t[0] * M[0]
for j in 1, 2, 3:
    h = h XOR (t[j] * M[j])
    for head in 0..7:
        c = 8 * (j - 1) + head
        row[c] = offset[c] + (h modulo size[c])
```

2-gram、3-gram、4-gramの順で各8行。シャッフル条件だけは参照実装の `nc_shuffle_in_bucket` を同じseed、slot、列番号で適用する。`row=0` は有効な番号なので無効行を0で表現しない。

### 5.3 Engram表から必要な行だけ読む

- 想定テンソルは `per_layer_token_embd.weight`、GGUF次元 `[256, 768022850]`、Q8_0。32値ごとのFP16スケール2 Bとint8の32 Bが8組で1行272 B。データ開始192 B、総長 `192 + 768022850 × 272 = 208902215392 B`。これらは公開メタデータに基づく照合条件で、実ファイルのヘッダーを優先して一致を確認する。
- 各列の `size > 0`、`offset + size <= 行数` と、アドレス `192 + 272 × row` から末尾までを64 bitで検査する。slot 0の24列は行 `0..384006167` に収まり、データ領域の先頭約97.28 GiBにだけ到達する。配布元の完全なファイルを保持し、切り詰めない。
- [公開のファイルマップAPI](https://github.com/gufo-org/gufo/blob/v0.44.0/include/gufo/ext/platform/mapped_file.hpp)経由で読み取り専用・要求時ページングを使う。`RawMappedFile` と `MapHint::kNone` を候補とする。表全体のGPU転送、ページ固定、全域の事前読み込みは行わない。
- まずは1回分の小分けした行群で、重複と既存キャッシュを除いたページだけを読む。ページをまたぐ行は両側を含める。読み出し順をまとめても、計算用配列は元のトークン順・列順へ戻す。作者の `MADV_WILLNEED` 相当の先読みは、SDKで使える範囲を確認し、冷間時の待ちが支配的なら追加する。
- ホストで `FP32(scale) × int8` に展開し、`[行数, 24, 256]` を `[行数, 6144]` として同じHIPストリームへ渡す。最初は参照に合わせ、131,072行のFP32キャッシュを上限候補とする。表の識別子と完全な行番号を照合し、衝突時は読み直す。共有してよいのは同一資産から復号した行だけ。

### 5.4 M4-Sparseで注入量を計算する

起動時、FP16の射影行列（Wkv）を[作者の変換順](https://github.com/RNA4219/NemoSand/blob/8daeed473b134b5d449faa974084494052331878/patches/llama_cpp_b13522/nemochonk.cpp.diff#L302-L326)でQ8_0化する。32値ごとに最大絶対値を127で割り、丸め前のFP32スケールの逆数で量子化する。整数は `lround` で丸め、`[-127,127]` に収め、保存するスケールだけをFP16へ変換する。全ゼロなら逆数を0とする。ファイル破損は読み込み時の照合で除外する。

1トークンの6,144値を `r` とする。以下は参照用の全幅計算。外部版では重み全体の長さ・ハッシュ・有限値を検査し、実際に使う後半6,144行（K2・V）だけを同じ順序で量子化・転送する。NemoChonkの既存のQ8演算を使う。全幅版とのビット一致を合成入力で確認した範囲は[CPU試験](../../../../../external/gufo-nemosand/tests/README.md)に記載した。

```text
[K0, K1, K2, V] = Wkv × r              各ベクトルは3,072値
X = streams[token, 2, :]                ブロック0完了時の第3ストリーム
R(y) = y / sqrt(mean(y²) + eps)         epsはNemoChonkのconfig.rms_eps
d = sum(R(X) × R(K2) × Wgate[2]) / sqrt(3072)
z = sqrt(max(abs(d), 1e-6))            d < 0 のときだけ符号を反転
g = sigmoid(z)
a = alpha[token] × keep × clamp(g - tau[token], 0, 1)
streams[token, 2, :] = X + a × V
```

[元のグラフ](https://github.com/RNA4219/NemoSand/blob/8daeed473b134b5d449faa974084494052331878/patches/llama_cpp_b13522/nemochonk.cpp.diff#L1321-L1384)ではゲートを計算してから `[0,0,1]` を掛ける。前2本は一切書き換えない。ゲート重みを0にしても `d=0` で `g≈0.50025` になるので、マスクを省略してはいけない。実装では `keep=0` や `a=0` の行の書き込み自体を省く。K0・K1の省略に関する実機での一致は再開後に照合する。

## 6. Gufoへの接続点

以下の変更対象はいずれも**外部で組み立てるモデル拡張の中**。リンクは対応するGufo v0.44.0の原本を示す。

| 箇所 | 接続する処理 |
|---|---|
| [起動とキャッシュ識別](https://github.com/gufo-org/gufo/blob/v0.44.0/src/models/nemochonk_nano/nemochonk_runner.cpp#L1200-L1358) | 設定・資産検査、語彙初期化、追加メモリの見積もり、エンジンへの所有権移譲、`BuildIdentity` への追記 |
| [SessionとScratch](https://github.com/gufo-org/gufo/blob/v0.44.0/src/models/nemochonk_nano/nemochonk_engine.hpp#L133-L155) | 既存のトークン履歴を利用。PrefillとDecodeの作業領域を分離し、GPU転送中のバッファを再使用しない |
| [Engine::Pass](https://github.com/gufo-org/gufo/blob/v0.44.0/src/models/nemochonk_nano/nemochonk_engine.cpp#L1515-L1534) | 通常Prefill、単独Decode、単独Verify。`Record` 後に履歴、先頭位置、行数、画像範囲、候補の親子関係を用意 |
| [Engine::LanesPass](https://github.com/gufo-org/gufo/blob/v0.44.0/src/models/nemochonk_nano/nemochonk_engine.cpp#L1745-L1783) | 並列Decode・Verify。各 `Lane` の `s / pos0 / row0 / rows` を用いてセッション別に行列を準備 |
| [Engine::Block](https://github.com/gufo-org/gufo/blob/v0.44.0/src/models/nemochonk_nano/nemochonk_engine.cpp#L1269-L1301) | 単独・並列共通の注入箇所。`il == 1` で既存の `if (!sc.hc_read_ready)` より前に一度だけ実行 |
| [PreparePrefixReuse](https://github.com/gufo-org/gufo/blob/v0.44.0/src/models/nemochonk_nano/nemochonk_runner.cpp#L573-L581) | 復元した接頭辞のトークンを履歴に反映。既存のサンプラーと検証器の初期化も維持 |

### 6.1 なぜブロック1で読み直すのか

Gufoは前ブロックの末尾の `HcWriteRead` または [`HcWrite2Read`](https://github.com/gufo-org/gufo/blob/v0.44.0/src/models/nemochonk_nano/nemochonk_engine.cpp#L1423-L1432) で、次ブロックが使う `sc.xa` と、必要な場合は `sc.xs` を先に作る。`sc.streams` だけ更新すると、そのブロックの演算が注入前の値を使ってしまう。

```text
ブロック0の末尾    streamsを書き、次の入力も計算済み
ブロック1の入口    有効な行があれば、stream 2だけを更新
                    sc.hc_read_ready = false
既存のHcRead        更新済みのstreamsからxaと必要なxsを作る
ブロック1の本処理   既存の型、正規化、演算順を維持
ブロック2以降       従来の融合処理をそのまま使う
```

Gufoの残差配置は `[token][stream][3072]`。llama.cppのビューや転置をそのまま持ち込まない。CPUで確定する有効行が一つでもあれば、ゲート結果をCPUへ戻さずブロック1の入力を全行読み直す。全行無効なら既存の先読みを使う。混在時、無効行の出力が単独生成と一致することを検査する。

### 6.2 生成・キャッシュ・キャンセルの契約

| 状況 | 正しい扱い | 見落とすと起きること |
|---|---|---|
| 長文の分割 | 通常の履歴から直前最大7件と現在行を取る。`Session::Record` は処理する複数行を先に入れるため、必ず各行の論理位置で切る | 未来の単語や次チャンクが先頭行の予測に混入する |
| 複数セッション | `LanesPass` が `Block(*lanes[0].s, ..., 0)` と呼んでも、行ごとの履歴には必ず各レーンのセッションと位置を使う | 先頭のユーザーの履歴が他のユーザーに混ざる |
| MTPの直列候補 | 追加処理は本体のVerifyへ適用。MTPの提案層や `MtpFollow` では二重注入しない。提案層には既存経路で本体の更新済み隠れ状態が届く | 同じ情報の二重加算、採択率低下 |
| MTPの分岐候補 | 下の表に従い、兄弟候補を除いた論理的な経路を使う。採択後は `Accept`、`AcceptTree` が確定した履歴だけを引き継ぐ | 棄却した語が次のn-gramに残る |
| 画像・ツール・思考 | `Session::InputRows` の範囲と画像用特殊IDを境界扱いにする。復元時も同じ境界を再現する。ツール・思考の制御記号は元の方言に従う | 画像の代用IDや前のターンから誤った行を引く |
| キャンセル・途中失敗 | 未完了の作業領域を破棄し、HIPイベント完了後に再利用。既存の中断処理へ失敗を返し、未確定の状態を保存しない | 中断後の別要求が古い列やゲートを読む |
| 層の途中で別要求を実行 | Prefillの途中でロックが解放されてもDecodeが上書きできない作業領域を使う。各小分け処理でキャンセルを検査 | 待ち時間の増大、領域の競合 |

[Gufoの木状候補の検証](https://github.com/gufo-org/gufo/blob/v0.44.0/src/models/nemochonk_nano/nemochonk_engine.cpp#L1893-L2029)では、4行目が常に3行目の続きとは限らない。`P` を検証開始前の確定履歴とすると、各経路の最後の行の窓は次のようになる。

| `tree_mode` | 物理的な行順 | 4行目で使う履歴 |
|---|---|---|
| 0 | a、d0、d1、d2 | P → a → d0 → d1 → d2 |
| 1 | a、d0、d1、d0の別候補 | P → a → d0の別候補 |
| 2 | a、d0、d1、d1の別候補 | P → a → d0 → d1の別候補 |

**復元時は履歴の内容を合わせる。** [共通キャッシュ](https://github.com/ToR-O3/gufo/blob/7f0edcfe9440da9c406179520fe46da5b72306fc/src/serving/text/component_text_cache.cpp#L2686)は `SetPromptContext` で今回の入力を関連付け、`CanContinue` で再利用可否を判定する。画像位置を再現できない場合はこの段階で候補を断り、浅い境界または最初から再計算する。再利用確定後に呼ばれる [`PreparePrefixReuse`](https://github.com/ToR-O3/gufo/blob/7f0edcfe9440da9c406179520fe46da5b72306fc/src/serving/text/text_model_runner.cpp#L669) で拒否するのでは遅い。

[標準版](https://github.com/ToR-O3/gufo/blob/7f0edcfe9440da9c406179520fe46da5b72306fc/src/models/nemochonk_nano/nemochonk_runner.cpp#L573)はここでID列を使わず、`RunPrefill` は履歴の長さが違うときだけ補う。外部版は完全ヒット・同じ長さの別履歴でも、渡された確定IDを `SetHistory` へ反映し、思考区間と直近の窓を作り直す。同じ表示文字列でも再利用時にトークンの区切りが変わり得るので、ホストが最終的に採用したID列で計算・照合する。下位試験でIDを受け取れない経路は復元直後に呼び出し側が再設定する。履歴不足を暗黙にPADで埋めない。

**キャッシュの識別**。従来の `BuildIdentity` に、有効時だけ以下を正規化して追加する。パス文字列だけには依存しない。

- 外部モジュールの計算仕様版、NemoSandの参照版、アダプタ・表・語彙・token map・メタデータの内容ハッシュ。
- 窓長、境界、slot、ストリームマスク、Wkvの変換方法、モード、親の `alpha / tau`、`phase.enabled`、ON時の思考用と回答用の各 `alpha / tau`、区間判定の版、シャッフル用seed。元のモデル、MTP、画像の識別は維持する。
- 検証用のキャッシュ保存先は通常版と分離する。`all` は入力列が同じなら履歴から再構成できる設計とし、追加の永続キャッシュ形式は作らない。

作者の[Prefill限定判定](https://github.com/RNA4219/NemoSand/blob/8daeed473b134b5d449faa974084494052331878/patches/llama_cpp_b13522/nemochonk.cpp.diff#L438)は `nt == 1` をDecode扱いする。Gufoでは1行のPrefillや複数行のDecodeがあるので、評価用には呼び出し元で入力・生成を区別する。プロンプトと生成で同じトークン列でも結果が変わるため、`prefill` ではリクエスト間の接頭辞再利用と永続キャッシュを無効にする。この条件で作者の挙動と異なる例は別に記録する。

評価専用の `prefill` は、`--cache-ram-bytes off` だけでは同じセッションの状態を再利用できてしまう。外部版で `prefix_reuse=false` とし、ディスクキャッシュの指定を拒否する。既存状態からの継続も必要に応じて `CanContinue` で断る。同じ依頼を再送し、再利用トークン数が0であることを確認する。

### 6.3 思考の開始・終了と各行の扱い

[標準のNemoChonk](https://github.com/gufo-org/gufo/blob/v0.44.0/src/models/nemochonk_nano/nemochonk_runner.cpp#L399-L410)は `[THINK]` と `[/THINK]` の反復を許す。思考するかはモデルが選ぶ。`reasoning_effort=low` でも思考が完全に消えるとは限らない。外部版は制御IDを語彙で照合し、本文の見かけの文字列には反応しない。

| 確定するトークン | そのIDを選ぶ温度 | 本体がそのIDを入力として扱うときのEngram | 次の温度 |
|---|---|---|---|
| 直答の先頭 | 回答 | 直前の `[/INST]` または `[/TOOL_RESULTS]` を受けて回答用 | 回答 |
| `[THINK]`（34） | 回答 | 制御行は注入しない | 思考 |
| 思考本文 | 思考 | 思考用 | 思考 |
| `[/THINK]`（35） | 思考。強制終了なら抽選なし | 制御行は注入しない | 回答 |
| 回答後の再度の `[THINK]` | 回答 | 制御行は注入しない | 再び思考 |

[作者の区間判定](https://github.com/RNA4219/NemoSand/blob/8daeed473b134b5d449faa974084494052331878/patches/llama_cpp_b13522/nemochonk.cpp.diff#L518-L553)に合わせ、Engramは各入力行の**直前まで**の論理履歴で判定する。通常の入力は親の値を使う。ID 1・2・3・7・17・18で通常入力に戻り、4・8で直答に移る。34・35で思考・回答へ移る。窓が制御記号で切れても、区間は次の境界まで保持する。先頭から一度だけ状態を進め、各行から全履歴を再走査しない。`think_bridge` は引き続き無効。

- トークン選択と入力処理の時点は別。`[/THINK]` を選んだ後、回答の先頭を選ぶ温度はすでに回答用だが、終了記号の行に知識は加えない。回答用の注入は最初の回答本文が入力された行で始まる。
- キャッシュ再利用時は確定した接頭辞からEngram区間を再構成する。新規要求の生成温度はその要求の設定と現在のターンで初期化する。完全ヒット、途中の思考からの継続、同じ長さで異なる履歴、検証中の枝ごとに区別する。乱数・未確定候補・前の要求の温度は再利用しない。
- 温度が違っても、同じ入力IDと同じEngram条件から計算したモデル状態は共有可能。Engramの有効な区間設定が変われば残差も変わるため、KV・再帰状態・ディスクの互換識別を変える。復号済みの表の行は同じ資産なら共有可能。

**生成と表示の境界を照合する。** サンプラー側では制御IDと制約状態を使う。[応答の解析](https://github.com/ToR-O3/gufo/blob/7f0edcfe9440da9c406179520fe46da5b72306fc/src/serving/text/generation_parse/src/parse/mod.rs#L134)には出力文字列から再思考を検出する経路がある。制御IDでの思考、同じ見た目の通常文字列、思考中に `[TOOL_CALLS]` へ移る場合を分け、思考終了位置とツール引数を通常応答・ストリーミングで照合する。厳格なJSON出力では値の途中で思考を再開させない。表示と生成で差が出た場合は原因がどちらかを記録し、共通パーサーの変更は別途判断する。

### 6.4 通常生成、MTPと並列の接続

1. `PreviewFirstToken` と `SelectNext` は同じ保留トークンを二度抽選しない。通常生成の `Advance` と並列の `AdvanceBatch`、MTPの `Anchor` と `Finish` で、確定するトークンごとに一度だけ区間を進める。温度切り替え時は両サンプラーから `reasoning_budget` を外す。外部版で要求ごとに残量を一元管理し、UTF-8文字の完結を待って強制終了IDを優先する。再思考で消費済み予算を復活させない。
2. 標準の [MTP候補生成](https://github.com/gufo-org/gufo/blob/v0.44.0/src/models/nemochonk_nano/nemochonk_speculative.cpp#L534-L561) は1回分の温度を受け取る。[共通検証器](https://github.com/gufo-org/gufo/blob/v0.44.0/src/runtime/speculative/speculative_verifier.cpp#L275-L314)も開始時の設定で抽選の要否を決める。外部版では温度が異なる要求に限り、候補生成と本体検証に別々の仮状態を持つ。候補は提案済みの親まで、本体は採択済みの親までを反映し、各位置で実際に提案した分布と本体分布から採択・棄却・補正を行う。全採択時の追加1個にも更新後の温度を使う。
3. 外部版で温度変化を含む検証の正しさを保証できない場合は、提案・抽選の前に通常生成を選び、理由を記録する。候補を見た後に処理方式を変えない。切り替え要求をすべて通常生成で処理した結果をMTP合格にはしない。温度別の提案・検証が必要な処理は外部版の実行器内で完結させる。
4. [候補を絞る処理](https://github.com/gufo-org/gufo/blob/v0.44.0/src/models/nemochonk_nano/nemochonk_runner.cpp#L126-L143) は温度と `min_p` に依存する。初期実装では切り替え中の一括検証を全語彙で行う。片側0のときも開始時の温度だけで全行を貪欲生成に固定しない。両側0では元の高速経路を維持する。
5. 木の別枝、並列レーン、途中棄却ごとに温度とEngram区間を分離する。補正トークンを `pending` として預ける時点では区間を確定しない。次の先頭として採用したとき一度だけ反映する。棄却した枝のマスク・行番号・区間・予算を破棄し、採択判定で消費した乱数は既存の検証手順に従う。

**確定通知の責任を分ける。** ホストは[単独](https://github.com/ToR-O3/gufo/blob/7f0edcfe9440da9c406179520fe46da5b72306fc/src/serving/text/text_model_runner.cpp#L1632)・[複数トークン](https://github.com/ToR-O3/gufo/blob/7f0edcfe9440da9c406179520fe46da5b72306fc/src/serving/text/text_model_runner.cpp#L1694)・[並列](https://github.com/ToR-O3/gufo/blob/7f0edcfe9440da9c406179520fe46da5b72306fc/src/serving/text/text_model_runner.cpp#L2078)の各経路で確定IDを `Accept` する。外部版が進めるのは検証用のコピーと自分が所有する状態に限る。ホストのサンプラーに同じIDを二重登録しない。中断・出力上限で返さなかった候補は次の要求に残さない。

**MTPの動作をどう数えるか。** [標準ランナー](https://github.com/ToR-O3/gufo/blob/7f0edcfe9440da9c406179520fe46da5b72306fc/src/models/nemochonk_nano/nemochonk_runner.cpp#L760)は検証グループが1〜2件なら候補を提案できる。3件以上では各要求が1行になり、[検証器](https://github.com/ToR-O3/gufo/blob/7f0edcfe9440da9c406179520fe46da5b72306fc/src/runtime/speculative/speculative_verifier.cpp#L294)は候補を作らず本体だけで進む。さらに[履歴検索](https://github.com/ToR-O3/gufo/blob/7f0edcfe9440da9c406179520fe46da5b72306fc/src/models/nemochonk_nano/nemochonk_speculative.cpp#L563)で候補が見つかると、MTPヘッドを通らず提案確率1として扱う。検証ごとにグループの実数、行数、候補の出所（MTPヘッド・履歴・提案なし）、採択・棄却・補正を残す。MTPヘッドからの提案が0件なら、その経路は未検証とする。

## 7. メモリと所要時間の見積もり

次の値は寸法からの計算。実機の常駐メモリやピーク値を示すものではない。Strix HaloのUMAではGPUとCPUが物理メモリを共有するので、GPUに割り当てた容量、WSLの上限、ページキャッシュを独立した空き容量として足し合わせない。

| 内訳 | 計算上の量 | 設計上の扱い |
|---|---:|---|
| Unsloth本体 | 約49.72 GiB | ファイル容量。実際の再配置、KV、再帰状態、画像、MTPは別途測る |
| Engram表 | 約194.56 GiB | 仮想アドレスに読み取り専用でマップ。必要なページだけをOSが保持 |
| 1トークンの表読み取り | 24 × 272 = 6,528 B | 論理量。4 KiBページのランダム読み取りでは実I/Oが増える。ページ跨ぎと重複あり |
| 展開後の入力と射影結果 | 24 KiB + 24 KiB / トークン | FP32で両方を持つ場合。マスク、転送用領域、行番号は別 |
| slot 0のWkvとゲート | K2・VのQ8_0は正味38.25 MiB、GPU配置で39.75 MiB、ゲート36 KiB | FP16元重みは全幅144 MiB。変換時のピークは別途測る |
| ホストの行キャッシュ | FP32本体128 MiB | タグ・管理領域、語彙、表のページキャッシュは別 |
| 射影の演算量 | 37,748,736積和 / 有効トークン | K2とVの2本。ゲートの発火前にキーが必要 |

標準の [Q8RowStride](https://github.com/ToR-O3/gufo/blob/7f0edcfe9440da9c406179520fe46da5b72306fc/src/models/nemochonk_nano/hip/nemochonk_kernels.hpp#L33) を使う場合、6,144列では各行に256 Bの余白が入り、K2とVの6,144行で1.5 MiB増える。スケール込みで `(6,400 + 384) × 6,144 B = 39.75 MiB`。全幅12,288行の比較版では79.5 MiBとなる。

Gufoは[最大32,768行のPrefillパス](https://github.com/gufo-org/gufo/blob/v0.44.0/src/models/nemochonk_nano/nemochonk_engine.hpp#L193)を扱う。K2とVを計算する場合、全行の入力と射影結果を同時に持つと1.5 GiBになる。外部処理だけを256行ずつに分けて12 MiBに抑える。重み、ゲートなどを含む追加領域の試算は全幅97.54 MiB、K2・V版51.79 MiB。Gufo本体の分割とスケジューラは変更しない。

- モデル起動時、Wkv・ゲート・作業領域をセッション数の見積もりに含め、既存のリソース集計と突き合わせる。メモリ不足を検出したら、必要量と残量を報告する。
- 同一モデル・同一問題を、参照行が初見の状態と再利用できる状態に分ける。OSのページキャッシュと拡張内の行キャッシュを区別し、再起動だけで冷間と判断しない。共有ホストのキャッシュを一括破棄しない。
- エンジンのロック中にSSD待ちが長引く場合は、行番号作成・先読みを前倒しする。比較にはホストのI/O時間、ページフォールト、行の再利用率、GPUへの転送時間、射影、ゲート、HC再読込の時間を残す。
- K2・Vだけの射影と行キャッシュは実装済み。重複した窓の再利用や読み出し順の変更は、必要性を実測してから判断する。

## 8. 作業計画と合格条件

CPU試験と実機の後1〜3（Engramなし）まで実施。未解決の例は[実機記録](RESULTS.ja.md)を参照。後4以降は凍結中。[6条件の試験票](../../../../../external/gufo-nemosand/tests/acceptance.csv)は再試験用のひな形。

### CPUでの準備と照合

以下は初回と更新時に使う手順。組み立てと合成入力による試験は実モデルなしで実施できる。

| 順 | 作業 | この段階で残すもの・完了条件 |
|---|---|---|
| 前1 | 標準版の外部化。第2.1節の版を固定し、標準版と改修版の生成元を共通にする。保存資料でSDK・ビルドID・依存を突き合わせる | 標準外部版で変えたのは配置、インクルードとビルド定義だけと差分で示す。必要なSDKがなければ取得・同時ビルド対象を特定する |
| 前2 | 温度制御を先に実装。起動時の既定、要求上書き、固定値、再思考、予算、ツールを扱う。第6.3節の境界をCPUで検査 | 制御ID列ごとの期待温度と予算の表。直答、再突入、強制終了、片側0、両側0、別要求への漏れを含める |
| 前3 | 設定とEngramの読み出しを実装。小さな試験データで語彙変換、24行の選択、Q8_0復号、射影、ゲート、区間別の値を照合 | 独立に求めた入力列・行番号・参照値と比較できるCPU試験。未知の設定、範囲外、破損を拒否。全OFF時は追加ファイルを開かない |
| 前4 | 外部版に注入処理と復元を接続。先に通常生成、次に並列・MTPの仮履歴と確定処理。HIP部分はコードとビルド準備まで | 分割、枝分かれ、採択・棄却・補正、中断、同じ長さの別履歴をCPUで追跡できる。実GPUの数値と実際の復元成否は保留 |
| 前5 | 比較手順と記録を用意。既存のモデル試験に加えて起動引数と通常のHTTPクライアントによる検査を準備 | 同じ入力ID・seed・制約で比較する試験票、記録項目、許容誤差の根拠、別ストアの配置と復帰手順。繰り返し用の試験票と実測記録を分ける |

### 実機での検証

対象、問題数、条件数、seed、総回答数、出力上限、見込み時間、必要資源、通常版への影響を明示する。見込み時間は最初の短い実測を基に更新する。

| 順 | 作業 | 次へ進む条件 |
|---|---|---|
| 後1 | WSLと検証用コンテナのGPU認識、GPU・システムRAMの空き、SSD、ポート、マウントを確認。保留したビルドと必要な取得を行い、第4.1節の方法で導入 | 実際のホストとSDKのビルドIDが一致し、診断で目的の提供者が1件だけ有効。既存Qwenの登録と通常版の環境は維持 |
| 後2 | 段階0。標準内蔵版を含む検証ホストで内蔵版と標準外部版を比較。次に対象ホストで標準外部版と改修版の全OFFを比較 | 各組で同じ条件の生成IDとlogitsが一致。未内蔵ホスト上の比較だけで内蔵版との一致を宣言しない。差が出たらまず外部化と機能追加を切り分ける |
| 後3 | 段階0a。Engramを外し、通常生成で起動既定と要求上書きを確認。次にMTP、混在、復元を確認 | 思考の開始、終了、再突入、ツール移行の各位置で期待した温度を使用。表の読み込みなし。実際のMTPヘッドの提案を確認 |
| 後4 | 段階1〜3。実資産を照合し、固定温度で共通の強さから開始。参照実装と同じ残差を使い、射影、ゲート、加算、HCの順に比較 | 24行とマスクが一致し、対象外の残差は不変。注入の発火を確認。初回読み出しと再利用時を分けて測る |
| 後5 | 段階4〜6a。区間別制御も有効にし、温度2通り × Engram 3通りを確認。分割、復元後の128トークン、1・2件でのMTP、4件混在、画像とツールを検査 | 確定した同じ履歴で温度・行番号・強さ・閾値が一致。設定間の誤再利用なし。標準版への復帰も確認 |
| 後6 | 段階7。第8.1〜8.2節のA→B→C→Dで品質・速度・メモリを比較 | 問題ごとの差、思考長、待ち時間、SSD負荷、GPU・RAMピークから各機能の常用可否を決める。6通りの動作確認と品質比較は別集計 |

SDKが合わない場合は第4.1節の同時ビルドを試す。外部版から必要な状態を扱えない場合は、失敗した最小の入力、足りないAPI、代替案を示し、本体への変更はそこで改めて判断する。メモリ不足時には到達した構成と不足量を残す。条件を軽くした試験は元の条件の合格に含めない。

### 工程別の合格条件

| 段階 | 何を確認するか | 判定に残す証拠 |
|---|---|---|
| 0. 外部化のみ | 内蔵版と標準外部版は内蔵の検証ホストで比較。実際の対象ホストで標準外部版と改修版の全OFFを比較 | それぞれ同じホストでSDK・生成物の識別、`extension list`、`diagnose`、提供者、入力ID、生成IDとlogits。全OFFで追加資産アクセスなし |
| 0a. 温度のみ | 表の指定なしで外部版の温度をON/OFF。まず通常生成、次にMTP・並列・復元 | 第6.3〜6.4節の位置別の抽選記録。固定時は外部化のみの版と一致。両モードともEngramへのアクセスなし |
| 1. データと語彙 | 語彙単独読み込み、マップ、列の境界、Q8復号、アダプタ量子化。短い入力・日本語・不完全UTF-8・制御ID・不正なヘッダー | 参照側の窓バイト列、再分割ID、24個の行番号が全件一致。行列の順序、スケール、壊れたファイルの拒否を記録 |
| 2. 注入 | 同じUnsloth版とアダプタを用いた参照パッチと比較。ブロック1直前に同じ残差を与え、射影、ゲート、加算後、HC再読込の順に照合 | 行番号・マスクは完全一致。非対象ストリームは不変。FP32参照との最大誤差、閾値前後の発火差、最初の差の位置。許容誤差は事前に固定し根拠を記録 |
| 3. 通常生成 | 無効、`alpha=0`、全区間有効。greedy、既知・未見の入力、1行と複数行、境界の前後 | 同一ビルド条件の無効時は標準版とlogits・生成IDが一致。有効時は行参照と実際の発火を両方確認し、同じ入力の分割変更でも出力が一致 |
| 4. 復元 | 追加Prefillなしの完全ヒット、部分ヒット、同じ長さの異なる履歴、分岐、ディスク再起動、設定変更、キャンセル | 再計算と復元後の行番号、logits、続く128トークンを照合。早期終了時は終端と長さも照合。異なる設定で誤ヒットなし |
| 5. 並列・MTP | 1・2件で実際のMTPヘッドを通す。4件混在で本体のみの処理から提案再開まで確認。入力長、レーン順、途中棄却、補正、木の別枝、全採択を変える | セッションごとの行番号とgreedy出力が単独ARと一致。第6.4節の出所別に提案・採択・棄却を記録。抽選時は位置別の分布と状態を検査 |
| 6. 実利用 | 画像の前後、ツール実行と結果、通常のチャットAPI、ストリーミング、日本語、全区間有効でのサービス再起動 | 入力境界、ツール名とJSON、応答終端、復元、通常ストアに戻した場合の動作。既存のQwen提供者も変わらないこと |
| 6a. 両機能の動作確認 | 温度の固定・切り替えそれぞれで、Engramなし・全区間共通・思考と回答で別設定の計6通りを確認 | 第6.3節の境界に沿って実効温度と各行の `alpha / tau` を照合。片方をOFFにしても他方の設定は維持。全OFFで標準版の挙動に戻る |
| 7. 常用設定の選定 | 第8.1節のEngram比較と第8.2節の温度・注入条件を個別評価 | 問題別の正誤、生成長、時間、メモリ、計測条件、生ログと集計の対応 |

参照実装とGufoの全エンジン間の丸め差を、移植ミスと混同しない。初めに同じ中間入力を使った演算単位の比較を行い、次にそれぞれの未改造版からの差分を見る。作者の `572/572` は作者の語彙変換検証であり、Gufo側では入力と期待値を確保できた件数だけを報告する。

Gufoの既存試験は [`nemochonk_nano_oracle`、`nemochonk_nano_batch_check`、`nemochonk_nano_cache_test`、`nemochonk_nano_spec_check`](https://github.com/gufo-org/gufo/blob/v0.44.0/src/models/nemochonk_nano/extension.cmake) を土台にする。エンジンを直接作る試験には明示的に同じ設定を渡す。標準の試験をそのまま通しただけでは、NemoSandを有効にした確認にならない。

### 8.1 品質・長考・速度の比較

1. **条件をそろえる。** 同じUnslothの2分割、テンプレート、入力ID、問題順、seed、出力上限、`reasoning_effort`、サンプリング設定、キャッシュ履歴を記録する。Engramの4群を比較するときは温度を1.00に固定し、MTPを切り、通常、シャッフル、Prefill限定、全区間の順序を入れ替えて比較する。作者の強制終了と通常運用は別集計。Gufoの[`reasoning_effort=low`](https://github.com/gufo-org/gufo/blob/v0.44.0/docs/models/nemochonk-nano.md#thinking)を思考の強制終了として扱わない。
2. **正解と時間を対にする。** 事実・数学・科学・日本語で問題別に採点する。改善・悪化した同一問題の数、回答欠落、思考と回答それぞれのトークン数、思考の強制終了、出力上限到達、反復を記録する。シャッフル条件でも同じ変化が出るかを調べる。
3. **速度を切り分ける。** 同じ入力長と出力長でPrefill、TTFT、Decode、要求全体の経過時間を測る。品質試験では `総経過時間 ÷ 正答数` も出す。正答0の場合は算出不能。短くなったために速く見える場合と、処理自体の高速化を区別する。
4. **実際に動いた機能を記録する。** 有効トークン、取得行、ゲート発火、キャッシュヒット、MTPヘッドと履歴検索それぞれの提案・採択を数える。第6.4節のとおり、4セッション実行中にも検証グループの大きさが変わる。設定枠数だけで「4並列MTP」と表記しない。

**Engramを常用する条件**　無効時の互換性、単独・並列・復元の整合性が前提。全区間の正答と正解あたりの時間を通常版・シャッフルと比較し、日本語やツールの悪化、長文時のI/O負担を併記する。効果が曖昧ならEngramをOFFにし、温度切り替え単独の効果は第8.2節のAで判断する。Prefill限定が有望でも、接頭辞の再利用規則まで検証できるまでは評価専用とする。

### 8.2 温度とEngramの効果を分ける試験

| 順 | 条件 | 判断すること |
|---|---|---|
| A | 外部版NemoChonk、Engramなし | 固定1.00、固定0.60、思考0.93→回答0.60、思考1.00→回答0.60の4条件で温度だけの差を測る |
| B | 温度固定1.00 | 第8.1節の4群を比較し、表の寄与とI/O負担を切り分ける |
| C | Engram全区間共通、`alpha=0.80`、`tau=0.05` | Aの4温度で、同じ温度のAとの差とBからの差を確認する |
| D | Engramの区間別制御をON | 親と両区間の値をそろえ、同じ温度のCと一致することを確認する。次に思考側だけ、回答側だけの順で `alpha=0` を試す。強さと閾値は一度に一つだけ変え、固定温度と切り替えの両方で比較する |

- 起動既定のまま送る通常クライアント、要求ごとの上書き、同値での固定、再起動で全OFFを確認する。初回の思考、直答、再思考、ツール、強制終了、思考0→回答0.60と逆方向を含める。`top_p=1.0`、`min_p=0.005`、`top_k=0` を基準にし、温度以外の条件をそろえる。
- 検証用ログで、要求、論理位置、枝、選択前後の区間、実効温度、実効 `alpha / tau`、行参照、発火、提案・採択・補正を突き合わせる。単独・混在・復元で同じ確定履歴に同じ設定が適用されることを確認する。MTPの抽選時は全文一致だけで判定しない。
- 切り替えOFFは同じ固定温度の基準版と比較する。Engramの区間別制御だけOFFなら親の値で動作し、Engram全OFFなら表のオープン・参照・追加GPU確保が0であること。各条件の正答率、思考長、上限到達、ループ、形式崩れ、応答時間を記録し、常用値は実測で決める。

**実装完了と常用設定の選定を分ける。** 両機能を実装し、第8節の動作確認で単独・併用・無効化を検証する。全区間共通の注入だけでは、区間別制御の確認を終えたことにならない。

温度の効果は同じ注入条件で比べる。固定1.00と思考1.00→回答0.60では回答温度だけを、思考1.00→回答0.60と思考0.93→回答0.60では思考温度だけを変える。区間別注入の効果は同じ温度でCとDを比べ、温度切り替えの有無でその差が変わるかを見る。改善が確認できた機能だけを常用し、効果が不明なら該当機能をOFFに保つ。

## 9. 保守と配布

- 更新時は [Gufo v0.44.0](https://github.com/gufo-org/gufo/tree/6162ae2b8e6a1368fa421eddf60ecca300c2869d/src/models/nemochonk_nano) を基準に、`Block` の融合、`Pass` と `LanesPass`、木状候補の並び、復元の契約、SDKと導入条件を点検する。[互換性の対象外](https://github.com/ToR-O3/gufo/blob/7f0edcfe9440da9c406179520fe46da5b72306fc/docs/extension-api.md#L19)の `experimental/` と `families/` 配下に依存する場合は改訂番号が同じでも差分を確認する。上流に同等の機能が入ったら該当する差分から削除する。
- NemoSandは[固定したコード版](https://github.com/RNA4219/NemoSand/tree/8daeed473b134b5d449faa974084494052331878)と学習済みアダプタのリリース版を独立に記録する。[原典のライセンス](https://github.com/RNA4219/NemoSand/blob/8daeed473b134b5d449faa974084494052331878/LICENSE)は `LicenseRef-MITNC-1.0`。利用者の除外条項と再配布時の条件がある。コード、重み、派生成果の扱いを区別し、通知・条件を確認する。Gufoと一括で通常のMITとして扱わない。
- Gufo本体、NemoChonk、DeepSeek、アダプタは別々に取得・版管理する。通常のDockerイメージ、Git、公開テストへ重みや利用者の入力本文を混入させない。運用ログには統計と識別子だけを出し、語彙の照合ログは専用の試験入力に限定する。
- 次回のGufo更新時は[凍結中の外部拡張の点検](../../../../customizations.md)に沿って変更点を記録する。標準機能との重複や互換性の変化は、再開時の移植判断に使う。

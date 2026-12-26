# Gufo v0.44.0 の取り込みと検査

[カスタム台帳](../../../customizations.md) · [v0.43の記録](../v0430/README.ja.md) · [公式の変更履歴](../../../../CHANGELOG.md) · [公式タグ](https://github.com/gufo-org/gufo/releases/tag/v0.44.0) · [UMA復帰後の作業計画](resume-plan.ja.md)

## 取り込みの基準

2026年12月21日、未マージの `codex/v0430-integration` の最終コミット `2b792e38` から `codex/v0440-integration` を作成した。公式 v0.43.0（`b4ffa663`）を共通の比較点にし、公式 v0.44.0（`6162ae2b`）までの差分を統合した。前回のBF16残差とキャッシュの再点検を含む。稼働用の設定とmainは変更していない。

台帳の主要24項目は継続16件、調整5件、公式を使用するもの3件。ビルド・登録・検査の4項目とQwen4のIQ4_XS expert経路は別に確認した。以下の結果は取り込み時の検査で、速度の比較は行っていない。

取り込み後の[改善候補と単体試験](optimization.ja.md)、[高速化前の実機検査](validation.ja.md)、[候補ごとの実機比較と採否](qualification.ja.md)を別に記録した。IQ4_XS expertの生成時のFP32融合と検証行間の重み再利用を `4727b74e` で採用した。Flash-NextのGPU振り分けとIQ3_XXSの端数処理は通常ビルドに加えていない。

### 計測したコードとPRの対応

[定例ベンチ](../../../reports/v0.44/benchmarks/v0440-review-20261225/README.md)と[実行ファイルの識別情報](../../../reports/v0.44/benchmarks/v0440-review-20261225/source-provenance.json)のコミット番号は、計測時の作業ブランチのもの。PR用の `codex/v0440-qwen-release` には、別作業のNemoSand外部拡張を含めずに次の3件を移した。

|変更|計測時の履歴|PRの履歴|
|---|---|---|
|基準データの取得と回帰試験| `92e02ca7` | `30f6d0f8` |
|IQ4_XSのFP32融合と検証行間の重み再利用| `4727b74e` | `7895ee10` |
|実機検査・最適化の採否と台帳| `7eb6058e` | `4403d46c` |

`7eb6058e` と `4403d46c` は `external/gufo-nemosand/` を除く全ファイルが一致する。実機で使用した4拡張とGufo本体のソースは同一。公式v0.44で追加されたNemoChonk-Nanoは本体の取り込みに含む。

## 今回調整した5項目

|対象|変更点と判断理由|確認したこと|
|---|---|---|
|混在量子化とexpert|本家もexpertの行列積を分離した。従来の `kernels_routed.hip.cpp` を廃止し、本家の[行列積](../../../../src/families/qwen/qwen4exp_engine/rocm/kernels_routed_gemm.hip.cpp)と[行の振り分け](../../../../src/families/qwen/qwen4exp_engine/rocm/kernels_moe.hip.cpp)に配置を合わせた。追加形式、GPU上のタイル作成、Q8の空きタイル除外を維持した。|共有WMMA、expert番号、Q8、外部IQ4_XS、分割投影をGPUで確認。|
|GGUF|公式のMXFP4とFlash-Nextで必要なQ2_0を同じ型表に収めた。128要素でそれぞれ68バイトと36バイトになる。|[量子化試験](../../../../tests/runtime/quant/ggml_dequant_test.cpp)でブロック長、符号化サイズ、端数行の拒否を両形式で確認。|
|拡張API|本家のQwen4用traitsとHIP演算の公開だけでは、Qwen4-35B-A3BのIQ4_XS gate/upの選択と融合演算までは提供されない。外部登録を維持し、公式の公開ヘッダーと両立させた。|公開範囲265パス、API 0.3.129。外部拡張を組み込んで検査。|
|DFlash2の継続状態|公式の保存形式21とブロック集約を採用。ドラフトの保存領域、LoRAの識別情報、失敗時の巻き戻しを保持した。保存・復元は[専用ファイル](../../../../src/families/qwen/qwen4exp_engine/engine_snapshot.cpp)へ移し、復元時は本家と同じく行番号を除いた検索用データを破棄する。|保存領域の計算、互換識別子とDFlash2の方針をCPUで確認。Q8_0を含むドラフト演算をGPUで確認。|
|思考・回答の温度|思考0、回答0.6の制約付き生成で、開始時の温度だけを見て抽選不要と判定した。受付、Qwen実行器、強制トークンの一括検証を共通の `may_use_random_sampling()` に揃えた。|[回帰テスト](../../../../tests/serving/text/text_model_runner_test.cpp)が修正前に失敗し、修正後に合格。両区間が0なら従来の一括処理を選択する。判定の再現であり、通常の0.93→0.60で出力不具合を観測したわけではない。|

## 本家に合わせた処理と継続理由

- **512分割、BF16 PLE、短い末尾**。スケジューラと `blaslt.cpp` は本家と同じ。深い文脈の選択、通常の行列積、注意機構も各カーネルファイルを公式と一致させた。公式のレジスターを使うWMMA、スコア行列を作らない選択、積和順の修正を採用した。
- **Q4_Kと並列生成**。本家の集約順の変更はQ4_Kのタイル幅ごとの丸めまで固定しない。[分割時の丸め](../../models/qwen4-35b-a3b/orca-mix-33g/CAUSE.ja.md)、[単一トークンARのセッション別GDN](../v0420/gdn-ar.ja.md)、[IQ4_XSの並列MTPでのFP32投影（Orcaで検証）](../v0410/README.ja.md#orcaの468並列mtpで出力が分岐した原因)はそれぞれ残した。Qwen4の標準Prefillには前回のBF16残差を使う。
- **Flash-Next**。外部PLEの照合、混在重み、HC/GDNの入力再利用、Q6_K出力、WSLでのグラフ抑止を維持。本家の出力ヘッドへのLoRA適用と、同じ履歴・候補・アダプターで貪欲生成するDFlash2要求の検証幅を揃える処理を採用した。Qwen 27Bの旧DFlashは別経路に残した。
- **メモリと保存**。旧形式20のキャッシュは再利用しない。手動削除は不要。外部PLEとBF16残差は同じ形式内でも識別する。raw promptの整列位置での予約、WSLでホストから書き込めるかの判定、VMMのガードは引き続き必要。
- **ビルドと運用**。公式のQwen共通ライブラリ選択、診断用コンパイラ情報、利用可能なモデルに応じた試験の登録を復元。独自の拡張初期化と日本語ASRの単一ファイル対応、Windows依存取得の再試行を維持した。ROCm 10.1のVOPD抑止は共通設定を優先し、外部拡張単体の設定は共通指定がない場合に限る。

## 検査そのものの修正

Flash-Next専用の継続レイアウト試験が、未集約のキーを2,048行保存する旧仕様を期待して失敗した。v0.44は4行のブロックが完成するたびに集約する。未完成のキーは最大3行で、入力分割の512トークンとは別の単位である。[公式の試験](../../../../tests/families/qwen/qwen4exp/continuation_layout_test.cpp)は同じFlash-Next形状で、AR、MTP、未集約分の拒否、短い文脈、TP分割まで検査する。

従来のCTest名を保ち、継続レイアウト、RoPEの2件、HC経路、MoEの2件、選択、候補検証の8件を共通試験に接続した。DFlash2方針は従来から共通。モデル固有のQ6_K試験は残し、語彙拡張を使わない検査で `SetDraftVocab` に空の拡張リストを渡した。

旧ディレクトリを指していた[Devlabの規則](../../../../src/models/qwen38_flash_next/functional/devlab.json)も修正した。共通エンジンの変更では両モデルを選び、対象ファイルに応じてFlash-Nextの量子化またはGDN検査を追加する。保存処理の変更は両モデルの継続検査に割り当てた。これらは自動選択の試験で確認した。

## 検証結果

WSL2、AlmaLinux-10、Docker、Radeon 8060S（gfx1151）、ROCm 10.1、Releaseを使用した。検査中だけASRを追加し、LLM用は `qwen`、`qwen38_flash_next`、`qwen4_35b_a3b`、`qwen4_routed_iq4` の4拡張とした。

|検査|結果|範囲|
|---|---|---|
|CPUのCTest|35件合格|初回修正後31件とCMake復元後7件のうち、同名3件を除いた数。共通バイナリを使う別名の試験を含む。日本語Qwen3-ASR-1.7B-JAの実ファイル読み込み、単一・分割チェックポイント、GGUF、制約、キャッシュ、MTP、DFlash2、TP制御など。|
|GPUの演算検査|17件合格|共通10件、Flash-Next 6件、Qwen4のIQ4_XS外部拡張1件。下記参照。|
|Rust|62件合格|CLI 40件、TP通信形式22件。|
|Python|79件合格|Devlab、機能試験の選択、温度比較ツールの単体試験。|
|リポジトリ|合格|C++書式1,692ファイル、ソース配置、生成物、拡張API・依存境界、Rustの登録とABI。ビルド用のソース・テストなど3,038ファイルをSHA-256で照合した。|

GPUでは、共通の `blaslt`、`hc_mix`、`hc_route`、`routed_wmma`、`select`、`verification_sampling`、`dflash2`、`f16_projection`、`moe_ids`、`moe_epilogue` を確認した。Flash-NextはQ6_K出力の経路、混在HC、IQ expert、量子化、GDN、MTPを検査した。[Qwen4のIQ4_XS外部拡張](../../../../external/qwen4-routed-iq4/tests/route_map.cpp)では合成重みで512分割の投影結果、タイル境界、融合出力、書き込み範囲を検査した。

## 取り込み時に未確認だった範囲

2026年12月25日にOrca、Unsloth、Flash-Nextの実GGUFで生成、8並列、キャッシュ復元、温度切り替え、画像入力を検査した。Flash-Nextの外部Q8_0 PLE＋8並列MTP、内蔵PLEの8並列ARとDFlash2の再現性、温度の内部ログも確認した。[実機検査と旧版比較](validation.ja.md)に出力の照合結果、時間差、通常起動案の制約を記録した。

[v0.43のUnslothで生成継続と全文再計算が分岐した件](../v0430/README.ja.md#unslothで残る差)はv0.44でも42トークン目に再現した。2台でのTP実通信、Windows CI、音声の文字起こし、NPUは未実施。[工程7の定例ベンチ](../../../reports/v0.44/benchmarks/v0440-review-20261225/README.md)では4構成の並列・温度切り替え・冷間起動を各3回測定した。並列は単独ARと756/756件一致。Flash-Nextの単独は履歴128Kまで測定し、v0.42とHTTP要求・再利用数・新規入力数・出力が144/144件一致した。固定負荷メモリは履歴なしと16Kを各3回測定した。Unslothの単独MTP・反復文12Kは再試行でも128トークンに届かず、速度を掲載していない。

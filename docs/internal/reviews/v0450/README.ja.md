# Gufo v0.45.0 の取り込みとカスタム点検

2026年12月26日 JST · [カスタム台帳](../../../customizations.md) · [前回の取り込み](../v0440/README.ja.md) · [公式リリース](https://github.com/gufo-org/gufo/releases/tag/v0.45.0)

**公式v0.45.0を基準に、旧版の28項目を見直した。** 公式3件、独自の条件を継続11件、新版に合わせて調整13件、不要になった独自実装を廃止1件。公式に部分合流した処理は該当する調整項目に含む。Qwen4の個別演算は台帳の内訳、NemoSandは凍結中の別枠。ビルドと対象CPU試験は通過した。取り込み後の[実機での数値比較](numerical.ja.md)は別に記録した。初期統合後の[Qwen4とGlimmer 1.5の最適化](optimization.ja.md)は、演算別の実測、見送った試作、温度制御の検査を含む。

その後、[定例4構成と追加4構成のベンチマーク](../../../reports/v0.45/benchmarks/v0450-review-20261226/README.md)を実施した。[比較表](../../../reports/v0.45/benchmarks/v0450-review-20261226/report.ja.html)に自作Qwen4 LangFix＋外部Engram Q8_0（MTP・DFlash2）とGlimmer 1.5のUnsloth・CHiPSを追加した。以下の取り込み時の検査と初期計画は当時の記録。

## 取り込みの基準

|役割|確認したコミットと扱い|
|---|---|
|作業の起点|[ToR-O3/gufo の main](https://github.com/ToR-O3/gufo/commit/7f0edcfe9440da9c406179520fe46da5b72306fc)（PR #20）。専用worktree `.worktrees/v0450-integration`、ローカルブランチ `codex/v0450-integration`。|
|点検台帳|[79c434b9](https://github.com/ToR-O3/gufo/commit/79c434b9c5f30c334c5787201dd7f500c8f07021) は上記mainを親とする台帳だけの変更。早送りでこのコミットまで取り込み、実装 `214f5270`、記録 `5d81a2e2` は履歴に取り込んでいない。|
|公式ソース|[v0.44.0](https://github.com/gufo-org/gufo/commit/6162ae2b8e6a1368fa421eddf60ecca300c2869d) から [v0.45.0](https://github.com/gufo-org/gufo/commit/3b440f2445c2901626220821dc0f0ebb7b6a52c1) まで。リモート `origin` は本家。管理先の確認にはToR-O3の認証と明示URLを使用。|

過去の統合がスカッシュされ、Gitが自動で選ぶ共通祖先はv0.44より古い。公式v0.44を明示した三者比較で変更を抽出し、競合52件（内容48、双方追加1、変更と削除3）を解消した。その後、公式v0.45のツリーから増減するファイル、ビルド登録、呼び出し元、試験条件を再点検した。公式からの差は `git diff v0.45.0 HEAD -- src include external tests cmake CMakeLists.txt` で確認できる。

## 本家の主な変更

[変更履歴](../../../../CHANGELOG.md)に基づく。以下の速度改善は本家の変更内容で、この環境での測定値はない。

- **起動とAPI**　モデルIDからの取得・起動、`--mtp-model` 単独指定時のMTP選択、`/ready`・`/health` の待機・実行件数、試験的なキャッシュ一覧とチェックポイントのイベント配信を追加した。
- **Qwen**　Flash-NextとQwen4で出力候補を先に絞り、確定できない行を全語彙で再計算する。ドラフト幅の校正、F16行の配置、カーネル、LoRA強度の異なる要求の一括処理を更新。Q6_K出力の余分なQ8_0コピーを削減し、DFlash2は本体のBF16埋め込みとQ6_K出力を参照できる。
- **修正**　幅の広い検証を中止したときに失敗を返す処理、TP=2の初回デコード、終了間際のRDMA送受信を修正。キャッシュでは実際にページを返せる状態を退避し、容量が小さいときの深い整列点や、生成中止時のプロンプト保存点を保護する。
- **その他**　NemoChonkのSSDからのexpert読み込み、共用PrefillとMTP検証、Qwen3-ASRなどの演算を更新。Loomで実現できない要求を拒否する変更と、Qwen3-TTSの2トラックの音声ストリーミングは公式の互換性注意項目。これらの動作確認は今回の範囲外。

## 公式へ戻した範囲と独自処理の境界

### 不要になった処理

- **Qwen 27Bの旧DFlash共通化を廃止。** 共有していた時期の経緯は[旧記録](../v0390/build-rust-audit.ja.md)を参照。現在は27Bだけが使い、Flash-NextとQwen4は `qwen4exp_engine` のDFlash2を使う。外出しした旧実装、型の移動、未使用の信頼度による候補打ち切り、専用登録と重複ファイル名の例外を除いた。`src/models/qwen/` は公式と差分ゼロ。27BのDFlash、継続、サーバー、画像入力の試験ターゲットはビルド済み。
- **旧登録と旧入口を廃止。** `cmake/Checks.cmake`、旧APIルート、旧テキスト起動ファイルは公式の削除に従った。必要な差分はモデル別の `extension.json`、Rustルーター、`src/serving/text/launch/` に置いた。外部WeightSourceからのDFlash2を一律拒否する旧判定は、公式が `DraftHead` で参照可能な重みを取得できるため除いた。独自形式のまま読めない重みは拒否する。外部PLEはGGUF供給元との組み合わせに限定する。
- **試験の重複を削減。** GPU・CPUプローブとMTP監査は公式の共通実装へ戻した。Flash-NextのAttentionと投影の2試験は、同じ形状に加えてテンソル並列時の形状も扱う公式の試験を呼ぶ。演算別の計測は公式の `qwen4exp_{attn,decode_attn,dense_gemm,hc_mix,routed_gemm}_bench` を使う。混在量子化用の `qwen38_flash_next_native_expert_bench` は残した。旧Argmax、候補選択、ID再配置の呼び出しを廃止し、現行の共通MTP試験と追加のQ4_K・Q6_K変換試験を分離。公式のセッション割り当て量とページ境界の検査を保持した。グラフ有効時は実際のキャプチャを検査し、WSLで直接実行する条件だけ実行ストリームを使う。
- **公式を継続する3項目** はPrefill配分、BF16のHC・PLE積和、短い末尾の段階判定。512はスケジューラの作業単位。入力全体を常に512で刻む処理は追加していない。Q4_Kの積和順序、残差精度、復元識別の保護はそれぞれ個別の理由で残した。

### Flash-NextとQwen4の演算

|条件|今回の選択と再確認点|
|---|---|
|内蔵・外部PLE|既定は内蔵。`--ple-model` の宣言から `provider_options`、`WeightSource`、本体とのメタデータ照合、キャッシュ識別まで確認。v0.45で追加されたCLIのモデル選択と混同しない。取り込み後に[Qwen4の外部Engram](#qwen4の外部engram)で生成・復元を確認した。|
|混在形式の投影と残差|公式のF16行には余白が入り得る。連続したF16行が必要な分離GDN・独自投影・IQ4_XS外部演算では、行間隔が違えば元のFP32を保持して詰め直す。共有側が同じ領域を読んでいる間は書き換えない。標準Stagesと外部Stages、LoRA、TPペアを区別する。|
|単一トークンAR|非投機で全要求1トークンならGDNをセッション別に処理する。公式の検証時バッチ処理にこの制限を広げない。Flash-Nextの8並列、Qwen4の6・2並列が過去の再現条件。|
|DFlash2|公式の形式別処理にIQ4_XS埋め込みとQ8_0ドラフトを加えた。Q6_Kヘッドは本体の実形式で判定する。公式の冒頭固定機能が入った `src/runtime/speculative/dflash2/` と、ここで使うQwen共通エンジンの有効窓は別実装。復元待ち行、失敗時の乱数・検索状態、セッション無効化を維持する。|
|Qwen4形状のIQ4_XS gate/up|隠れ幅2,048、expert幅512、256 expert、選択8。対応する外部演算の登録と同層のgate/upの一致を確認する。PrefillではQ4_K downと組み、WMMA・SwiGLU融合からFP16を渡す。GPUでのタイル作成は標準処理・対応層に限定。16行以下の小タイルと128行枠、空き枠を区別する。|
|Qwen4の生成・並列MTP|[v0.44候補03](../v0440/qualification.ja.md)の外部演算は維持。非Prefillの1〜8行はFP32融合、検証を9〜64行にまとめられ作業領域に収まるときだけ重み展開を共有する。down・LoRA・後段の処理単位を保つ。Flash-NextのQ8_1入力と区別する。|
|Q4_Kの丸め|[分割差の履歴](../../models/qwen4-35b-a3b/orca-mix-33g/CAUSE.ja.md)から、MMQのスケール積と2回の積和順序を残す。公式が導入した行並べ替えは対応する組み合わせで使用し、Q4_K down、空タイル、書き出し先を個別に扱う。|

開発の契機と前回の実測対象は `orcarouter/Qwen4-35B-A3B-abliterated-GGUF` Mix-33G。`unsloth/Qwen4-35B-A3B-GGUF` UD-Q4_K_XLは並列・分割・復元の対照にも使った。Mix-33Gの前回の短縮率を他の配布物に当てはめない。実行時の分岐に配布名は使わない。

### 温度、メモリ、ASR、ビルド

- `--thinking-temperature` と `--temperature` を別々に保持する。HTTPの `thinking_temperature` は未指定・nullで継承し、0でも上書きする。Rustの解析・C ABI・起動既定・`/props`・サンプラー・TP転送を照合した。思考と回答のどちらかに抽選があり得るとき、現在の温度だけでは貪欲生成専用の処理を選ばない。通常の固定温度では公式の制約付き検証を使う。温度切り替え対応を宣言しないモデルには起動時・要求時にエラーを返す。
- 公式のキャッシュ退避とホスト容量計画を使う。raw promptを途中保存するときの容量見積もり、WSLのエクスポートと書き込み可能なCPUマッピングの区別、予約領域末尾の保護を維持した。日本語ASRは単一ファイル優先と出力重み共有だけを補い、公式の音声演算を使用する。
- IQ4_XSの外部ライブラリは組み込み時の登録が必要。公式の公開ヘッダーや一般の共有モジュールだけではこのフックを設定できない。ROCm 10.1のVOPD抑止、Windows依存取得の再試行とチェックサム照合は継続する。Windows、NPU、別コンパイラーでの必要性は今回未検証。

## NemoSand

**凍結継続。** [保存版](https://github.com/ToR-O3/gufo/tree/5d81a2e2/docs/internal/models/nemochonk-nano/nemosand)のREADME、設計、結果と[パッチの参照先](https://github.com/ToR-O3/gufo/blob/5d81a2e2/external/gufo-nemosand/patches/nemochonk.patch)を読み、公式タグ間で比較した。`src/models/nemochonk_nano/` の変更は試験を含め56ファイル。統合版の同ディレクトリは公式v0.45と同一。パッチ適用、移植、資産取得、NemoSandのビルド・試験は行っていない。

|点検対象|公式v0.45で確認した差分|再開時に必要な判断|
|---|---|---|
|1. 構造・残差・正規化・制御ID|`nemochonk_config.hpp` と `text/` は公式タグ間で差分なし。埋め込み幅3,072、語彙262,144、残差3本。`Engine::Pass`・`Block` と並列処理、expertのSSD読み込み、事前計算の取り扱いが変わった。|保存版のブロック1・残差ストリーム2（0始まり）への加算に続き、`hc_read_ready` と正規化済みの `xa`・`xs` が加算後の値を使うか確認する。連続入力、並列枠の `row0`・`pos0`、画像・ツール境界を分ける。保存版の制御ID 34・35はモデル語彙と再照合する。|
|2. SDK・登録・置換|モデル名 `nemochonk_nano`、登録入口 `nemochonk_nano_register`。メタデータは `>= 0.3.90`、公開依存用のexports宣言なし。新たにSSD読み込み用オプションとHIPソースが加わった。今回の検査ホストはNemoChonkを含めていない。|[公式の同名置換条件](../../../extensions.md)に従い、再開時のホストに内蔵されるかとexportsの有無を再判定。SDK・ホストのビルドIDを合わせ、登録・ビルド対象・新オプションを照合する。宣言範囲だけで旧バイナリの互換性を判断しない。|
|3. サンプラー・再思考・MTP|`nemochonk_runner.cpp` に `NemoChonkCoupled`、`NemoChonkGuided`、検証用サンプラーの選択があり、`nemochonk_coupled.cpp` と `nemochonk_speculative.cpp` の候補選択・検証が変わった。|思考温度、強度、閾値の変更は確定した制御IDに合わせる。提案中の仮状態、採択後、棄却・補正後、ツール移行を分離する。[保存結果](https://github.com/ToR-O3/gufo/blob/5d81a2e2/docs/internal/models/nemochonk-nano/nemosand/RESULTS.ja.md)のseed 510では再突入ID 34が棄却され1054に補正され、対のない35が出た。この条件を必ず再確認する。|
|4. キャッシュ・復元・並列|`PlanPrefill` は固定上限から `PromptPassRows` に変わった。共有時の幅は4,096行、`kPassRows` の上限は32,768。`nemochonk_state_layout.cpp` は状態の読み書きに先立って `SettleRollback(true)` を呼ぶ。|確定トークンだけを履歴に残し、破棄候補と他の並列枠を混ぜない。RAM・ディスク、部分復元、分割境界を跨ぐ場合にlogitsを照合。表・語彙・アダプタ・注入条件が異なる保存状態を識別する。|
|5. 本家Engramとの合流|公式にはDeepSeek V4.1向けEngramがある。NemoChonk側にはNemoSandの語彙変換、M4-Sparseによる加算、思考・回答別の強度や閾値の登録がない。|公式に任せられるのは標準のモデル読み込み、expert転送、サンプラーと復元の基盤。追加表とアダプタの制御には外部側の接続が引き続き必要。SDKの更新だけでは代替できない。|

前回確認したのはUnsloth NemoChonk-Nano-95B-A7B-Preview UD-Q4_K_XLでEngramを無効にした動作。追加資産約209.05 GBに展開・ビルド・キャッシュ分の余裕が必要。容量確保と別途の再開指示まで保留する。

## 取り込み後の実機検査

[数値比較の結果](numerical.ja.md)と[ケース別の集計](numerical.json)を参照。Qwen4とFlash-Nextの全14ケース、450回答で同一経路の本文が両版一致した。Qwen4の確定IDと全語彙スコアも47,232ステップすべて一致した。Unslothで生成した履歴の復元と全文再計算が42番目に分かれる現象は、両版で再現した。

### Qwen4の外部Engram

2026年12月26日、数値比較の後にQwen4-35B-A3Bの `serve llm` に `--ple-model` を追加した。Engramのハッシュ設定と層の重みは本体に残し、検索表 `per_layer_token_embd.weight` だけを外部GGUFから読む。モデルディレクトリを `/models` にマウントした場合の起動例を示す。

```sh
gufo serve --sessions 1 llm \
  --model /models/Qwen4-35B-A3B-Uncensored-LangFix-Agentic-GGUF/Qwen4-35B-A3B-Uncensored-LangFix-Agentic-Q4_K_XL.gguf \
  --ple-model /models/engram/Qwen4-35B-A3B-engram-Q8_0.gguf \
  --served-model-name custom --context 4096 --think off --speculative mtp
```

- 外部表は `qwen4exp` のQ8_0、128要素×160,003,584行。本体の各ヘッドの範囲から必要な160,003,086行を求め、末尾の498行を許容した。表だけのファイルでは、同じ形状の別モデル用の表を内容から判別できない。対応する組を指定する。
- 表を欠く本体はQwen4の形状とPLE設定があり、外部表を指定した場合だけ受け付ける。外部表にハッシュ設定がある場合と内蔵表を差し替える場合は、従来どおり設定一式の一致を要求する。
- 共通ランナーでPLEの識別値を求めた直後に戻る処理を取り除いた。本家の表の配置判断、コピー行数の調整、ドラフトの識別を経て起動する。外部表の識別値はディスクキャッシュとTPの照合に含めた。

WSL AlmaLinux-10、gfx1151、ROCm 10.1、Qwenの4拡張を選んだReleaseビルドを専用Dockerで確認した。実行ファイルのSHA-256は `73f9a70444604aa61383492190048e9f9642de1cbbb53b23b92d8fbca0219abf`。

|確認した条件|結果|
|---|---|
|分離した本体と外部Q8_0|両ファイルのマッピングと表の21,760,487,424バイトを確認。必要な行をファイルから取得。通常生成と内蔵MTPで「日本の首都は東京です。」と回答。MTPは5候補中3トークンを採用。|
|同じ入力の再利用|初回とRAM復元、サーバー再起動後のディスク復元で、64トークンの本文・トークン列・APIの対数確率が一致。復元時は2,060入力すべてを再利用。|
|起動時の誤指定|外部表の省略と、本体を外部表に指定した場合の両方を拒否。|
|既存の内蔵表|Unsloth UD-Q4_K_XLで外部指定を省略。保存済みv0.45の `cold`、`ram`、`ram-follow` と各128トークンの本文とAPIの対数確率が一致。|
|CPU試験|共通部とモデル別の6件が合格。新規試験は最終有効行のQ8_0復号、行不足、幅違い、メタデータの部分指定を確認。|

外部表の異なる2組でのキャッシュ分離、TP実機、外部表とDFlash2の併用は未試験。正式ベンチと通常環境への反映は行っていない。検証ログはローカルの `docs/benchmark/runs/v0450-engram/` に保存した。

## 取り込み時の検証結果

AlmaLinux-10のWSLから検査専用Dockerを使用。GPUを渡さず、通常版とは別のコンテナで実施した。ROCm 10.1、gfx1151、CMake Release、`BUILD_TESTING=ON`。テストでは `-UNDEBUG` を確認した。実行用イメージの差し替えやモデルサーバーの運用変更は行っていない。

|検査|結果と限界|
|---|---|
|ビルド|`gufo --version` で0.45.0、拡張API 0.3.145を確認。Qwen 27B、Flash-Next、Qwen4、外部 `qwen4_routed_iq4`、Qwen3-ASRを選択。CLI出力検査用にMiniMax H3、Qwen-Image 2.1も追加。生成は実施していない。通常構成の配布パッケージ、全拡張、Windowsは未検証。|
|GPU用ターゲット|Flash-Nextの演算・モデル試験群、共通MTP・DFlash2、routed WMMA、外部IQ4タイル対応、メモリ領域と待機境界、27BのDFlash等をコンパイル・リンク。Flash-Nextの2試験から公式実行ファイルを参照することもCTestの一覧で確認した。GPU実行は0件。|
|CPU CTest|**288件合格、失敗・スキップ0件**。GPU試験の重複整理後に、このうちFlash-NextのCPU試験12件を再実行し全件合格。CLI、HTTP、起動オプション、温度、制約、TP、継続キャッシュ、Qwen、GGUF・量子化、日本語ASRを選択。追加の独立IQ参照値は型21・23・20の行とexpert間隔を照合。ASRは既存 `Qwen3-ASR-1.7B-JA` の708テンソルを読み込んだ。音声認識は未実施。|
|Rust|`gufo-chat-request`、`gufo-cli`、`gufo-tp-wire`、`gufo-api`、`gufo-text-launch`、`gufo-serve-host` の **253件合格**。コンパイラーとrustdocを1.100.1に統一。|
|Python|Devlab 81件、影響範囲15件、思考温度の比較手順3件、Qwen回帰12件の **111件合格**。温度試験のHTTP相手は試験用サーバー。モデルの回答品質や性能を測ったものではない。|
|起動・要求|`serve llm --help` で `--ple-model` と2温度を確認。無効値3を拒否し、0.93・0.60と外部PLEの同時指定は意図的に存在しない本体パスのオープンまで到達。要求の継承・null・0上書き、`/props` の有無はCPUで確認した。実モデルでの区間切り替えは未確認。|
|静的検査|生成ファイル、ソース配置、拡張API（271パス）、依存境界・循環、Rust登録とC ABI、文書リンク、C++ 1,837ファイルと変更Rustの整形を確認。ソース、試験、ヘッダー、ビルド定義など3,490ファイルは作業ツリーとコンテナでSHA-256一致。|
|診断と旧データ|[比較器と手順](../../../../tests/functional/qwen_regression/README.ja.md)を更新。選別した行は `FullHeadRow`、通常行は `ReadVerificationRows` で読む。診断パッチは `git apply --check` と別コピーの2翻訳単位のコンパイルを通過。本体には未適用。旧データの再生で分割の不一致、並列修正の前後、Unslothの復元差を再検出した。|

### 検査の途中で直した問題と制約

- 拡張宣言から落ちていた `--ple-model`、DFlash2の旧引数、モデル試験の移動先、Devlabの重複ラベル、HTTPエラー本文の二重読み込みを修正。CLIの期待値は温度ヘルプの差だけを更新し、画像・動画の登録不足は検査ビルドの選択を直して解消した。
- 既存Nix環境に新しい圧縮済み `qwen3pre_256.bin.gz` がなく、NPU事前成果物を対象外にして構成した。読み取り専用のNixストアで `nix shell` の再マウントが拒否されたため、同じ環境のclang-format 21.1.8で公式 `tools/ci/check-format.py` を直接実行した。`nix flake check` は未実施。
- 親版との `git diff --check` では公式配布の出力見本、フォントのライセンス、文書などに行末空白・末尾空行が残る。指摘の15ファイル121か所は、該当行が公式タグにもあることを照合した。出力見本は空白も検査対象のため公式由来の行を保持した。公式との差分のうち文書以外と、親版から変更した独自文書を別途検査した。ビルドには未指定メンバーや未使用オプション等の警告があり、警告ゼロの判定はしていない。

## 取り込み時に挙げた確認項目（初期計画）

1. **数値一致を先に確認する。** [前回の検査](../v0440/validation.ja.md)と[採用後の結果](../v0440/qualification.ja.md)を参照し、v0.44基準とv0.45で同じモデル・入力・設定・履歴を揃える。単独、並列、分割、RAM復元、再起動後のディスク復元を分け、生成IDと最初の差のlogitsを保存する。Unslothで復元と全文再計算が42トークン目で分かれた既知条件は、両版の同一経路でも比較する。
2. **新しい演算経路の境界を優先する。** Flash-Nextの内蔵・外部Q8_0 PLE、AR・MTP・DFlash2、Qwen4の2配布物で、HCの行間隔、Q4_K丸め、GDN状態、16・128行のタイル境界、LoRA有無、候補の提案・採択・棄却・補正後の確定位置を照合する。温度0.93→0.60と0を含む切り替え、選別済み出力の全語彙への再計算も確認する。
3. **改善候補は未採用。** 公式のF16行間隔に外部演算を合わせて再変換を省けるか、出力候補の絞り込み後も検証行間の重み再利用が効くかを調べる。公開API変更の費用、空タイル・行順の制約、生成コードのレジスター退避と実行回数を確認し、一変更ずつ比較する。前回保留したFlash-NextのGPU振り分けと、遅くなったIQ3_XXS融合は再導入していない。
4. **正式ベンチは別作業。** 指示後に[前回の4構成とHTML](../../../reports/v0.44/benchmarks/v0440-review-20261225/README.md)・[集計](../../../reports/v0.44/benchmarks/v0440-review-20261225/summary.json)を基準に各3回。Flash-Nextは内蔵PLE＋MTPとDFlash2、Qwen4はMix-33G内蔵MTPとUnsloth UD-Q4_K_XL＋MTP。前回と公式値は通常背景、今回実測だけ緑とし、規定出力長に達しなかった前回のUnsloth反復12Kを比較値にしない。

# v0.39の構築・Rust移行とカスタム台帳の棚卸し

2026年12月4日、公式 `v0.39.0`（`ca42c176`）とfork（台帳 `635a48d1`、製品 `c322dc7a`）を照合した。[台帳](../../../customizations.md)の17項目と、表外のVOPD設定を対象にした。製品への組み込み漏れ、Rustへの再移植を要する項目は見つからなかった。棚卸しで見つかった3件を自動検査に組み込み、同日、WSLのStrix Halo（gfx1151）で検証した。

## 対応結果

|対象|v0.39に追加した検査|今回の結果|
|---|---|---|
|共有量子化|FP32・FP16カーネルと関連ヘッダーの変更でFlash-Nextと27Bの両方を選ぶ。Flash-Next固有の変更では同モデルの数値試験を選ぶ。|独立したCPU参照と9形式・115,200値が完全一致。GPUではIQ4_XS・IQ4_NL・Q4_K・Q5_K・Q6_Kの行列演算、埋め込み、共有expert、バッファ境界の検査に合格。[数値試験の登録](https://github.com/ToR-O3/gufo/blob/7f0edcfe9440da9c406179520fe46da5b72306fc/tests/models/qwen38_flash_next/CMakeLists.txt)|
|Flash-Next DFlash2|共有DFlash2の変更で27BとFlash-Nextを選ぶ。Flash-Nextでは `discovery`・`state-edges`・`cache`・`cache-depth` を対象とし、専用のQ8_0ドラフトを `--dflash-model` で渡す。|v0.39製品のロードログで `speculative=dflash2` を確認。初回とキャッシュ復元後で入力31・生成50トークン、ドラフト提案44・採用43がそれぞれ一致。キャッシュヒットは0→31、回答全文も一致。[起動引数](../../../../tests/functional/devlab_models.py)|
|セッション別GDN|モデル指定の `qwen38_flash_next.gdn_ar_c8` を追加。2,040トークン入力から復元し、8セッションを0・1・4・9・20・41・57・69ステップずらして開始する。|8セッション×128ステップ×2回、全2,048ステップで単独実行と全語彙のlogitsがビット一致。復元16回で位置と全状態バイトが一致。各回59回、実際に8並列に達した。試験時間93.6秒。[回帰試験](https://github.com/ToR-O3/gufo/blob/7f0edcfe9440da9c406179520fe46da5b72306fc/tests/models/qwen38_flash_next/continuation_adapter_test.cpp)|

実機では不具合が出たToR-O3 ZH-Hangul-Ban32260のUD-IQ4_XSを使用。8並列の入力は[旧版比較](v036-comparison.ja.md)の診断入力とSHA-256が一致した。適用前v0.39で以前に観測した差は8並列・行7・ステップ39で最大0.119665。今回の27BとDevlab標準のFlash-Next UD-Q4_K_XLの確認範囲は試験計画の選択まで。Flash-NextのDFlash2ドラフトは配布元の固定リビジョンと手元のファイルのSHA-256を照合した。[固定したモデル資産](../../../../src/models/qwen38_flash_next/functional/devlab.json)

機能試験ハーネスの単体テスト227件とバンドル工具の5件が合格。配布用バンドルからCPU・GPUの3試験を実行し、すべて合格した。実機試験後は通常版v0.36の元モデルが `/ready` を返し、処理中・待機中の要求はともに0件だった。

## 対応前に見つかった検査の不足

|優先度|対象|確認した事実|対応と合格条件|
|---|---|---|---|
|高|共有量子化演算の自動選択|Flash-Nextの [native_quant.cpp](https://github.com/ToR-O3/gufo/blob/91e84a097619cb628d2b8a619484eefeb02512f5/src/models/qwen38_flash_next/kernels/rocm/native_quant.cpp) は共有のFP32・FP16演算を直接呼ぶ。`prefill_quant_gemm.hip`、`prefill_fp16.hip` を別々に変更ファイルとして渡しても、`impact.py` は27Bの4プロファイル、Devlabの計画は27B Q4だけを選んだ。|[モデルの選択規則](../../../../src/models/qwen/functional/devlab.json)と機能試験の規則で、該当する共有演算にFlash-Nextを追加する。追加形式を含む数値fixtureとFlash-Nextの該当経路が選ばれ、27Bの検査も残ること。|
|高|Flash-Next DFlash2の自動選択|実際に `tests/functional/impact.py` に共有の `src/families/qwen/dflash/executor.cpp` を渡すと、27BのQ4/Q8のoff・dflash2だけが選ばれる。Flash-Nextの `runner.cpp` や `kernels/rocm/batch.cpp` ではFlash-Nextのoff・mtpだけが選ばれる。Devlabの起動コマンド生成に `mode='dflash2'` を渡しても `--speculative dflash2 --mtp-model …shared-Q8_0.gguf` となり、DFlash2の重みを渡せない。|モデル別の [impact](../../../../src/models/qwen38_flash_next/functional/impact.json) と [Devlab設定](../../../../src/models/qwen38_flash_next/functional/devlab.json)、[共有DFlash2の規則](../../../../src/models/qwen/functional/impact.json)を更新して集約ファイルを再生成する。DFlash2専用の試験構成にドラフトと `--dflash-model` を組み合わせる。[コマンド生成](../../../../tests/functional/devlab_models.py)で正しい引数が得られ、共有部変更で両モデルが選ばれ、Flash-Nextでドラフトの実使用とキャッシュ復元を確認できること。|
|高|セッション別GDNの8並列AR回帰|回避パッチは `batch.cpp` の分岐を変更した。比較試験の実測はある。既存の [モデル試験の登録](https://github.com/ToR-O3/gufo/blob/7f0edcfe9440da9c406179520fe46da5b72306fc/tests/models/qwen38_flash_next/CMakeLists.txt) と変更時の自動選択には、当時の8セッションの開始位置・復元履歴で各ステップを単独実行と照合する試験がない。|[原因調査で差が出た条件](v036-comparison.ja.md)を、モデルを明示して選択できるGPU回帰試験にする。旧経路で実際に差を捉えた診断を残し、製品候補で全スロット・全ステップが一致すること。過去の速度試験では適用前の版でも24/24回答が一致したため、速度試験だけではこの不具合を検出しきれない。|

**軽量PR検査の追加候補。** forkで追加した `qwen3_asr_checkpoint_test`、`qwen38_flash_next_float_weights_test`、`qwen38_flash_next_native_quant_test` はCTestに登録され、CPU全体を実行するNix検査の対象に入る。短縮版の `check-pr` には3件とも入っていない。優先するのは、単一ファイルと重み共有を一度に通すASR試験。短縮版に追加する場合は各モデルの `extension.json` の `tests` に指定し、生成済みCMake定義を更新する。[PR対象生成元](../../../../tools/ci/generate-infrastructure.py)・[短縮版の対象](https://github.com/ToR-O3/gufo/blob/7f0edcfe9440da9c406179520fe46da5b72306fc/cmake/Checks.cmake)・[日本語ASRの試験](../../../../src/models/qwen3_asr/tests/checkpoint_test.cpp)

**モデル配布の扱い。** 製品のRust版 `gufo model list --json` で、Flash-Nextの配布部品は `weights / mtp / mmproj`、27Bは `weights / dflash / mmproj` だった。Flash-Nextは手元のファイルを `--dflash-model` や `--ple-model` で指定できる。これらもモデルIDから取得する運用に変える場合に限り、配布元・版・ハッシュを決めて `extension.json` と `models.lock.json` に追加する。[Flash-Nextの起動オプション](../../../../src/models/qwen38_flash_next/extension.json)・[Rustのモデルカタログ](../../../../src/ext/extension_manager/src/model/catalog.rs)

## 現行の構築経路

- 公式タグのCargoワークスペースはv0.36.0で14、v0.37.0で20、v0.38.1で23、v0.39.0で31メンバー。GGUFヘッダー解析はv0.36.0からRustにある。safetensorsのヘッダー解析はv0.38.1までに移行済み。v0.39.0ではモデル・拡張管理CLI、HTTPクライアント、ASRの通信処理などが移り、C++側の窓口とテストの配置も変更された。[変更履歴](../../../../CHANGELOG.md)・[言語ごとの担当範囲](../../../../src/platform/ffi/rust_bundle/AGENTS.md)
- 製品入口は `nix build .#release`。NixがCMakeのlock選択を有効にし、CMakeがCargoを `--locked` で起動し、Rustの静的ライブラリをリンクする。今回、保存済みの製品を `--version` で実行し、`c322dc7`、API 0.3.66、lock選択と11拡張を確認した。Flash-Next、27Bを含むqwen、日本語ASRのproviderはいずれもavailable。[製品ビルド](../../../../.devops/nix/package.nix)・[Cargoの呼び出し](../../../../src/platform/ffi/rust_bundle/CMakeLists.txt)・[拡張のlock](../../../../extensions.lock)
- 公式タグとのfork差分で、`src/` 配下のテストを除くC++・HIP実装ファイルは48本。保存済みの同製品のビルドログで46本のオブジェクト生成と製品リンクを照合した。残る `cpu_ops.cpp` と `reference.cpp` は検査用のCPU参照ライブラリに属し、CMakeの `EXCLUDE_FROM_ALL` 指定どおり製品には入らない。[Flash-Nextのターゲット定義](../../../../src/models/qwen38_flash_next/extension.cmake)

## 台帳との照合

|台帳の対象|v0.39で有効な実装と検査|
|---|---|
|Q/IQ/Q2_0・Q5_0 expert|RustのGGUFヘッダー解析が `sink.tensor_bytes` を呼び、C++の行サイズ表がQ2_0を64要素・18バイトと判定する。モデルのprobeとGPU実装はC++・HIP側。別のRust型表は不要。[Rust側](../../../../src/formats/gguf/src/header.rs)・[C++側](../../../../src/formats/gguf/cpp/gguf_reader.cpp)・[実GGUF形式のprobe試験](https://github.com/ToR-O3/gufo/blob/7f0edcfe9440da9c406179520fe46da5b72306fc/tests/models/qwen38_flash_next/probe_test.cpp)|
|HCの層別形式判定、HC/GDNのF16入力再利用、BF16 HC/PLE、浮動小数点重み|形式選択・アップロードはモデル側、入力再利用・丸め・外部Stagesへの引き渡しはROCm側。これらの実装ファイルは製品の構築対象。型や入力の切替を個別に測った記録は[v0.38.1の検証](../v0381/README.ja.md)にある。[重み](https://github.com/ToR-O3/gufo/blob/91e84a097619cb628d2b8a619484eefeb02512f5/src/models/qwen38_flash_next/weights.cpp)・[実行部](https://github.com/ToR-O3/gufo/blob/91e84a097619cb628d2b8a619484eefeb02512f5/src/models/qwen38_flash_next/kernels/rocm/executor.cpp)・[Stages境界試験](https://github.com/ToR-O3/gufo/blob/7f0edcfe9440da9c406179520fe46da5b72306fc/tests/models/qwen38_flash_next/stage_seam_test.cpp)|
|Flash-Next単一トークンARのGDN|非投機、かつ各項目が1トークンのバッチでセッション別GDNを選ぶ。製品パッチと[単独・8並列の実測](gdn-ar-c8-speed.ja.md)に対応。上記の8並列AR回帰試験に登録済み。|
|外部PLE、拡張API|providerオプションからWeightSourceへ渡し、永続キャッシュの識別子にPLEの指紋を含む。旧 `TextRunnerOptions::ple_model_path` も互換用に維持。SDKはv0.39の公開ヘッダー配置と指紋に追従済み。[受け渡し](../../../../src/models/qwen38_flash_next/runner.cpp)・[識別子](https://github.com/ToR-O3/gufo/blob/91e84a097619cb628d2b8a619484eefeb02512f5/src/models/qwen38_flash_next/continuation_identity.cpp)・[C++呼出規約](../../models/qwen3.8-flash-next/external-ple.md)|
|Q6_K出力のMTP|GPUへのロード時に対象のQ6_KをQ4_Kに変換し、公式の候補選択に渡す。変換用HIPソースには丸めを保持する個別コンパイルオプションがある。[GPUロード](https://github.com/ToR-O3/gufo/blob/91e84a097619cb628d2b8a619484eefeb02512f5/src/models/qwen38_flash_next/kernels/rocm/device_model.cpp)・[コンパイル設定](../../../../src/models/qwen38_flash_next/extension.cmake)|
|Flash-Nextと27BのDFlash2、DFlash2の継続状態|両モデルの製品ターゲットが共有ライブラリをリンクする。保存・複製時の遅延GDN具体化はC++のアダプターとexecutorが担当。Flash-Nextの実ドラフト生成と復元後の回答一致は上記のHTTP試験で確認。27B実モデルのv0.39試験は未確認。[共有部](https://github.com/ToR-O3/gufo/blob/91e84a097619cb628d2b8a619484eefeb02512f5/src/families/qwen/dflash/CMakeLists.txt)・[継続状態](https://github.com/ToR-O3/gufo/blob/91e84a097619cb628d2b8a619484eefeb02512f5/src/models/qwen38_flash_next/continuation_adapter.cpp)・[v0.39の実測範囲](qualification.json)|
|WSL eager、共有expert並行化・校正|WSLのグラフ再生判定、共有expertの校正と混在形式の演算はモデル実行部。 `AMD_SERIALIZE_COPY=2` は手元の通常起動設定で与える環境変数。製品に焼き込まれる値とは区別する。[実行部](https://github.com/ToR-O3/gufo/blob/91e84a097619cb628d2b8a619484eefeb02512f5/src/models/qwen38_flash_next/kernels/rocm/executor.cpp)|
|raw prompt整列checkpoint、メモリ圧力と断片化|整列位置での `CaptureBytes` の選択は移設後のサービング層、ホストの空き容量の下限・マッピング判定・VMM末尾保護はHIP層にある。forkのテストのコメント2か所には旧 `src/core/hip` 表記が残る。ビルド入力は現行パス。[checkpoint](../../../../src/serving/text/text_model_runner.cpp)・[HIPメモリ](../../../../src/runtime/hip/state_page_pool.cpp)・[旧表記1](../../../../tests/runtime/mem/address_reuse_test.cpp)・[旧表記2](../../../../tests/runtime/mem/region_fault_test.cpp)|
|日本語ASR|HIPのモデル初期化からC++の `LoadModelDirectory` に入り、単一ファイルを選び、ヘッダー解析をRustへ渡す。出力重みの共有はロード後にC++が適用する。合成checkpointで単一ファイル・2分割・欠損を今回再確認した。[モデルロード](../../../../src/models/qwen3_asr/loader.cpp)・[HIPの呼出元](../../../../src/models/qwen3_asr/hip/text_decoder_runtime.cpp)|
|Windows CIの依存取得|ccache・vcpkgの再試行はWindows製品ビルドの依存取得に残る。Gufo本体からlibcurlを外した後も、CIの取得処理はWindowsのツールを使う。検査はworkflowと依存定義の照合まで。[Windowsビルド](../../../../.github/workflows/windows-build.yml)・[依存定義](../../../../vcpkg.json)|
|表外のVOPD設定|本体のHIPフラグをSDKプロファイルにも書き出す。保存済みGPU検査ビルドのHIPコンパイルコマンド115/115と生成済みSDKの `CMAKE_HIP_FLAGS` に抑止フラグがある。[本体の設定](../../../../CMakeLists.txt)・[SDKへの引き渡し](../../../../cmake/GufoExtensionSdk.cmake)|

棚卸し時に実行したのは製品CLI、テスト選択、Rustワークスペース・C ABI・拡張API検査、インフラ生成物の一致検査、SDK配置4件、保存済み検査バイナリによるCPU試験3件（GGUF reader、量子化、日本語ASR）。棚卸し時のGPU生成・性能値には版別の保存済み実測を使った。追加検査の実測は上の対応結果に記載した。Windows nativeと27Bの実モデル動作は今回の検証範囲外。

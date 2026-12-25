# カスタム台帳

ToR-O3版Gufo v0.44.0の適用条件と、公式実装に戻した処理を記録します。[統合・検証記録](internal/reviews/v0440/README.ja.md)に検査の内容と未確認の範囲を記載しました。

## v0.44.0で使うカスタム

未マージの[前回統合版](internal/reviews/v0430/README.ja.md)（2b792e38）を基に、公式 v0.43.0（b4ffa663）から v0.44.0（6162ae2b）までの変更を取り込みました。

「公式」は公式の実装を使用します。「継続」は前回から独自処理を引き継いだ項目、「調整」は今回、実装や接続先を変更した項目です。方針と実モデルでの検査状況は分けて記載しています。

### 実装と運用の適用範囲

|対象|方針|実装|
|---|---|---|
|Q/IQ/Q2_0、Q5_0 expert|調整|公式の `kernels_routed_gemm.hip.cpp` に混在形式の演算をまとめた。公式のQ5_1・Q8_0・Q5_K・Q6_Kのdown並べ替えを幅512と640で使い、Flash-NextのQ5_0・IQ4_NL・Q2_0では幅640で最大640スロットまでexpert順に並べる。経路選択と書き戻しで同じ条件を使う。|
|HCの層別形式判定|継続|HCの幅は形状で、F16正規化の可否は次に入力を受け取る層の重みで判断する。2台でPrefillを分担する経路も同じ形状判定を使う。|
|HC/GDNのF16入力再利用|継続|標準Stagesで共有可能なF16入力を再利用する。外部StagesのFP32入力とバッファの重なり検査を維持し、LoRA適用時は必要な入力を確保する。|
|単一トークンARのGDN|継続|全員が1トークンの非投機生成ならGDNをセッション別に計算する。[Flash-Next 8並列](internal/reviews/v0390/gdn-ar-c8-speed.ja.md)・[Qwen4 Orca 6並列とUnsloth 2並列](internal/reviews/v0420/gdn-ar.ja.md)。|
|Prefillの512トークン分割|公式|待っている短い入力や状態保存があるとき、公式スケジューラが1回分を最大512トークンに制限する。2,048トークンを一括で処理する場合もある。expertの幅512とは別の値。|
|Q4_Kの丸め順序|継続|共通の `qwen4exp_mmq/mmq.hpp` でスケール積と2回の積和の丸めを明示する。分割位置で出力が変わった[原因と対照試験](internal/models/qwen4-35b-a3b/orca-mix-33g/CAUSE.ja.md)を参照。|
|BF16 HC・PLEの積和|公式|公式 `rocm/blaslt.cpp` が両モデルのPLE key/value投影を固定順で計算する。独自のアドレス判定は不要。|
|PrefillのHC残差|継続|配布名による精度の切り替えは行わない。標準StagesのQwen4は幅の広い演算でBF16を使う。通常のパスと2台用のペア処理で判定を共有する。Flash-Nextと独自StagesはFP32を維持。|
|残差精度と継続キャッシュ|継続|BF16を使うモデルの保存識別子に `prefill_residual=bf16` を加える。公式の保存形式は20から21に更新。Flash-NextにはBF16の識別子を加えない。旧版のキャッシュは削除せず、再利用を避ける。|
|浮動小数点重み|継続|公式のBF16可逆圧縮（C12）と投影処理を使い、Flash-Next専用の重み転送と量子化も保持する。|
|GGUF・量子化の読み込み|調整|Qwen4とFlash-Nextが共有する設定の符号なし配列項目で負値を拒否し、非負の符号付き整数配列も受け取る。公式MXFP4（型39、32要素17バイト）と独自Q2_0（型42、64要素18バイト）を区別し、Q2_0の復号処理を保持。|
|外部PLE|継続|Flash-Nextの `--ple-model` で本体と外部テーブルのメタデータを照合し、WeightSourceで寿命を管理する。外部ファイルの識別値をキャッシュに含める。公式の低速ストレージ対策と併用。|
|拡張API|調整|公式のQwen4用traits公開と外部IQ4_XS演算登録を併存させ、APIは0.3.129。制約付き複数トークン生成と温度切り替えの対応可否を個別に伝える。|
|Q6_K出力のMTP|継続|公式の単入力Q6_K投影と複数セッションの処理を使う。Flash-Nextのドラフト語彙投影、MMQとsketchの条件を保つ。|
|DFlash2|継続|公式の先読みと、同一履歴・同一候補の貪欲生成で検証幅を揃える処理を使う。Flash-NextのIQ4_XS埋め込み、Q6_K出力、Q8_0ドラフトを維持し、グラフ使用可否を提案処理にも渡す。|
|DFlash2の継続状態|調整|公式の集約済みブロック数を使い、保存と復元を `engine_snapshot.cpp` に集約。ターゲットより先にドラフトが進んだバッチの失敗時は抽選・検索状態を巻き戻し、壊れた継続状態の再利用を防ぐ。保存サイズにはLoRA識別情報を含め、DFlash2には通常のAR用コスト見積もりを流用しない。|
|Prefillと短い末尾|公式|処理段階でPrefillを区別する。広い投影でのF16再利用は別に判定し、SSMの境界処理は公式の共通実装を使う。|
|WSLのデコード|継続|WSLでFlash-Nextの形状に該当するときだけGPUグラフを無効化する。Qwen4まで一律に無効化しない。転送同期の `AMD_SERIALIZE_COPY=2` は起動環境の設定。|
|共有expert並行化・校正|継続|混在形式のMoEと共有expertの校正を維持し、共有expertのgate/upと出力ヘッドに公式のLoRAを適用する。デコード時の別ストリーム先読みはGPUグラフ使用時に限る。[WSLでの切り分け](internal/reviews/v0400/external-ple-decode.ja.md)。|
|raw prompt整列checkpoint|継続|パス途中で保存できる場合は整列位置を指定して容量を見積もる。分割して保存する場合は現在状態の容量を使う。予約できなければ追加の分割を行わない。|
|メモリ圧力と断片化|継続|公式のcgroup制限下のGTT見積もりとセッション数調整を使う。ホスト空き容量の下限、WSLでCPUからのマッピング可否とエクスポート可否を分ける判定、VMMの末尾ガードを保つ。|
|日本語ASR|継続|単一の `model.safetensors` があれば優先し、なければ2分割版を使う。重み共有が有効で出力重みが欠けた場合だけ入力埋め込みを使う。公式の入力サンプルレート処理と話者・時刻付き応答を取り込む。ASRは別イメージで運用する。|
|Windows CIの依存取得|継続|Ninjaの再試行、GitHub Release経由のccache取得とSHA-256照合、vcpkg初期化の再試行とアーカイブ取得の代替経路を維持する。vcpkgのSHA-512検証は有効。|
|思考・回答の温度切り替え|調整|起動時の `--thinking-temperature` と要求別の `thinking_temperature` を0～2で受け、指定時は `/props` にも出す。MTP候補とバッチ計画に加え、制約付き生成で区間をまたぐときも、どちらかで抽選が必要なら貪欲生成専用の一括処理を使わない。TP=2では思考区間がある場合に指定値も相手側に送る。|

### ビルド・登録・検査で維持する差分

|対象|適用範囲と理由|
|---|---|
|外部ライブラリの初期化|組み込みライブラリ用の `INITIALIZER` でQwen4-35B-A3BのIQ4_XS expert演算を登録する。Gufo本体への組み込みビルドが必要。通常の共有モジュールには適用しない。|
|gfx1151とROCm 10.1|共有ライブラリと拡張を含むHIP翻訳単位でVOPD命令生成を抑止する。`qwen4_routed_iq4` 側の追加指定は共通設定がない場合に限る。コンパイラ更新時に必要性を再評価する。|
|Flash-NextのPR検査|継続レイアウト、DFlash2方針、RoPE拡張、起動オプションの4件を `cmake/Checks.cmake` に追加。起動オプション以外は共通エンジンの検査を使用する。Devlabでは共通エンジンの変更を両モデルに割り当て、GDNと量子化の該当パスで専用検査も選ぶ。|
|従来のDFlash|旧Qwen 27B用の処理を `src/families/qwen/dflash` に置き、モデル側から接続する。Flash-NextのDFlash2とは検査対象を分ける。|

診断時のコンパイラ情報、Qwen共通ライブラリの選択、選択外のモデルに依存する試験の除外は公式CMakeに合わせました。

## 継続するカスタムの改善候補

版ごとの棚卸しでは、上の「継続・調整・公式」とは別に次の点を確認します。既に動く機能を残す判断と、高速化案を新たに採用する判断を分けます。

|観点|確認すること|
|---|---|
|公式からの応用|本家が変更した演算と対象GPUを特定し、独自処理でも同じ負荷が生じているか調べる。|
|モデル間の応用|Qwen4-35B-A3BとFlash-Nextの間で、重み形式、行配置、丸め、expert数、空き枠の扱いが共通か確認する。|
|外部化|公開済みの拡張APIで実現できる範囲と、本体に追加する処理、登録がないときの動作を明記する。|
|再検証|以前に見送った理由と、今変わった前提を対にして残す。過去に不一致を起こした条件をもう一度検査する。|
|生成コード|同じコンパイラーと設定のバイナリで、レジスター退避、スレッド専用メモリ、演算順を確認する。実行回数は別に測る。|
|費用対効果|改修を一つずつ切り替え、同じ入力で出力と時間を比較する。局所的な短縮が実モデルでも再現するか、次回の取り込みで保守する差分に見合うかを記録する。|

[v0.44の試作と適用条件](internal/reviews/v0440/optimization.ja.md) · [実機比較と採否](internal/reviews/v0440/qualification.ja.md)

2026年12月25日、Qwen4-35B-A3BのIQ4_XS expert向けに候補03（01を含む）を採用した。Flash-Next形状のGPU振り分け（04）は2,048入力の短縮を確認できず保留。IQ3_XXSの融合WMMAで空区画を省略する案（05b）は実重み3層の512入力で遅くなり、実モデルの内蔵PLEでも所要時間が1.78〜3.38%増えたため見送った。いずれも配布モデル名を判定に使わない。

## Flash-Nextと共通エンジン

Flash-Nextのモデル登録、形状、MTPコスト表はモデル拡張に置き、推論と継続キャッシュをQwen4と同じ `qwen4exp` エンジンに接続します。

| 対象 | 共通エンジンでの扱い |
|---|---|
| 内蔵・外部PLE | 内蔵テーブルを既定とし、外部テーブルは `--ple-model` で指定する。外部ファイルの識別値をディスクキャッシュキーに含める。 |
| 並列AR | Flash-NextとQwen4で全リクエストが単一トークンの非投機生成なら、GDNの状態更新をセッション別に実行する。 |
| DFlash2 | IQ4_XS埋め込み、Q6_K出力、Q8_0ドラフトを扱う。復元時にターゲットとドラフトの状態を同じトークン位置へ戻す。 |
| 量子化・Prefill | Flash-Nextの形状でQ/IQ形式、HC/GDNのFP16入力再利用、BF16積和の順序を使う。Qwen4向けIQ4_XS gate/upは`qwen4_routed_iq4` 拡張が扱う。 |
| WSL | Flash-Nextのデコードをeagerで実行し、重みの先読みはGPUグラフを使う場合に限る。 |

[Flash-Nextの旧版との実機比較](internal/reviews/v0400/flash-next-shared-engine.ja.md)

## Qwen4-35B-A3Bのexpert演算

Orca Mix-33Gの読み込みと生成をきっかけに、IQ4_XSの外部演算を追加した。実行器は配布名や層番号を見ず、モデルの形状と層ごとの重み、登録された演算で経路を選ぶ。Mix-33Gでは前半24層が該当する。ほかの配布物で同じ条件を満たす層にも適用できるが、同じ速度や精度を保証するものではない。

| 対象 | カスタム |
|---|---|
| 読み込み | IQ4_XS expertは、外部演算が登録済みで、同じ層のgate/upがともにIQ4_XSかつ形状が2,048×512×256のときに受け付ける。 |
| GPUでのexpert振り分け | Qwen4の標準Stagesのうち、Prefillで対応するWMMAを使う層でGPU上にタイル一覧を作る。IQ4_XSには空き枠を扱える外部演算の登録も必要。対応しない経路ではCPUへ件数を戻す。空き枠の -1 はQ8演算がexpert番号を読む前に除外する。 |
| IQ4_XSのPrefill | downがQ4_Kのとき、gate/upをWMMA化してSwiGLUを融合し、FP16行をdownに渡す。expertごとの行数が16以下なら小さいタイルを使う。 |
| 分割時の出力 | 公式の分割制御とBF16 PLE積和、独自のQ4_K丸めを併用する。標準Stagesの幅の広いPrefillではHC残差をBF16に保つ。 |
| 生成時のFP32融合 | `4727b74e`。Qwen4-35B-A3B形状でgate/upがともにIQ4_XS、選択expert数8、非Prefillの1〜8行なら外部演算でSwiGLUまで融合する。未登録なら従来の別演算を使う。 |
| 複数要求での重み再利用 | 同じ形状・量子化の検証を9〜64行にまとめられ、作業領域に収まる場合、同一expertの2行で重みの展開を共有する。FP32の積和順序を維持し、down投影は元の単位で実行する。[実機比較](internal/reviews/v0440/qualification.ja.md)ではMix-33Gの異なる8入力で短縮、同一入力では逆転もあった。 |
| 並列MTP検証 | Prefillの残差とは独立に、Qwen4-35B-A3BのIQ4_XS gate/upを外部FP32経路で実行する。Flash-Next向けのQ8_1を使う共有演算はこの経路から外す。[実機比較](internal/reviews/v0410/README.ja.md#orcaの468並列mtpで出力が分岐した原因) |
| 実機で確認した範囲 | [v0.44の基準版](internal/reviews/v0440/validation.ja.md)では、分割と並列生成をOrca Mix-33GとUnsloth UD-Q4_K_XLで確認した。IQ4_XS外部演算の実測はMix-33G。ほかのIQ4_XS配布物は未検証。 |
| 過去の測定 | [v0.42の定例ベンチ](benchmark/reports/v042/report.ja.html)にOrca・Unslothのv0.41とv0.42の値を掲載する。 |

[改修コミットと検査結果](internal/models/qwen4-35b-a3b/ORCA-INTEGRATION.ja.md) · [定例ベンチ](internal/models/qwen4-35b-a3b/benchmark-20261207/report.ja.html)

[v0.43の実モデル検査](internal/reviews/v0430/README.ja.md#再点検後の実モデル結果)では両モデルの8並列と入力キャッシュ復元が一致した。Unslothでは生成済みの状態から続けた出力と、履歴を全文入力し直した出力に[改修前から差が残る](internal/reviews/v0430/README.ja.md#unslothで残る差)。

## 関連資料

- [v0.44の統合・検証記録](internal/reviews/v0440/README.ja.md)
- [v0.43の統合・検証記録](internal/reviews/v0430/README.ja.md)
- [v0.42の統合・検証記録](internal/reviews/v0420/README.ja.md)
- [v0.42のレポート一覧](reports/v0.42/README.md)
- [v0.41の統合・検証記録](internal/reviews/v0410/README.ja.md)
- [v0.40の統合・検証記録](internal/reviews/v0400/README.ja.md)
- [v0.39の構築・Rust移行とカスタムの棚卸し、3件の回帰検査の結果](internal/reviews/v0390/build-rust-audit.ja.md)
- [v0.39.0の採否・実機検証](internal/reviews/v0390/README.ja.md)
- [v0.38.1の採否・実機検証](internal/reviews/v0381/README.ja.md)
- [バージョン別レポート](reports/README.md)
- [共通ベンチ方針](benchmark-policy.md)

# カスタム台帳

[Gufo v0.45.0 統合・検証記録](internal/reviews/v0450/README.ja.md) · [8構成のベンチマーク](reports/v0.45/benchmarks/v0450-review-20261226/README.md) · [前回の記録](internal/reviews/v0440/README.ja.md)

## v0.45.0の棚卸し

ToR-O3/main の `7f0edcfe` から分岐し、公式 `v0.45.0`（`3b440f24`）の実装を基準に、前版の24項目とビルド・登録・検査の4項目を見直した。**公式だけで目的を満たす箇所は公式に戻す。必要な機能も、新しい処理に合わせて差分を絞る。** 各行の判断はソース上の扱いを示す。取り込み後の実モデル出力は[版間の数値比較](internal/reviews/v0450/numerical.ja.md)を参照。初期統合後に追加した変更は次節にまとめた。

「公式」は公式実装を使う項目、「継続」は独自の条件や処理を維持する項目、「調整」は公式の変更に対応して接続先や条件を変えた項目。「廃止」は用途がなくなった独自処理。部分的に合流した箇所は各行に記載する。

### 統合後の追加と対象

新規の高速化はQwen4とGlimmer 1.5を優先し、Flash-NextとMix-33Gは保守と定例測定を続ける。共通処理の適用は形式と形状で決める。[診断の条件・実測値と不採用の試作](internal/reviews/v0450/optimization.ja.md)を参照。

表中の速度は変更ごとの比較実験の値。改修後の4構成を同じ手順で測り直した結果は[定例ベンチの追加4構成](reports/v0.45/benchmarks/v0450-review-20261226/README.md#追加4構成)を参照。

|対象|変更内容と採否|実測した配布物と結果|
|---|---|---|
|Qwen4のEngram|ファイル上の幅128の表で、大きなバッチの後続行を先読みする。小さい要求や独自の読み出し処理は維持する。|LangFix Agentic Q4_K_XL＋外部Q8_0、Unsloth UD-Q4_K_XL内蔵IQ4_NL|
|Q5_K expert|幅128のタイルで上位ビットを直接抽出する。Q4_Kの丸めとQ6_K downの展開は維持する。|同上|
|[Q8_0の行キャッシュ](reports/v0.45/benchmarks/qwen4-five-20261227/README.md)|非常駐・標準読出しの幅128のQ8_0表で、128 MiBの行領域を最大986,895行まで利用。128K通常文でファイル読出行が約13%減少。単独Decodeの向上は未確認。|LangFix Agentic Q4_K_XL＋外部Q8_0。展開、単独・並列MTP、共有キャッシュの変更は試作。|
|[128K通常文のDFlash2](reports/v0.45/benchmarks/qwen4-dflash2-128k-20261227/README.md)|Qwen4-35B-A3B＋外部Engram Q8_0の単独・制約なしの最大値選択で、位置131,072以降は採用実績に応じて候補の出力を最大3行に絞る。採用が続くと元の上限に戻す。|自作LangFix Agentic Q4_K_XL＋DFlash2 Q4_K_Mで3設問×2巡の中央値73.69 → 76.95 tok/s。Unsloth内蔵IQ4_NLは対象外。|
|[DFlash2の先頭候補](reports/v0.45/benchmarks/qwen4-90-20261227/README.md)|上記の単独生成で出力を3行に絞ったとき、先頭は再採点の1位、2個目以降は補正後の1位を提案する。本体の照合は維持。|自作LangFix Agentic Q4_K_XL＋外部Q8_0、従来のDFlash2 Q4_K_Mで128K通常文6件の中央値73.28 → 76.39 tok/s。Inco Q4_K_Mは設問2が低下。|
|[128K通常文の追加8案](reports/v0.45/benchmarks/qwen4-layout-20261227/README.md)|追加採用なし。重みの配置、GDNの更新間隔、MTPとDFlash2の候補選択、Engram先読みは従来の処理を維持。第2候補への分岐は保存記録で試算。|自作LangFix Agentic Q4_K_XL＋外部Q8_0で、DFlash2の先読みが3問の待ち時間を28.73→20.01 msに短縮。通常文2巡で速くなったのは3/6問。|
|[Glimmer拡張](../external/muse-glimmer/README.md)|v0.6.1を固定し、CHiPSのトークナイザー、Q5_K・Q6_K投影、不要なFP32出力の省略、通常生成の提案停止と温度切り替えに対応。|Unsloth UD-Q4_K_XL、CHiPS Abliterated JP-Agent Mac32GB Q4_K_M。いずれもテキスト生成。|
|Glimmerの投影|[小規模なQ6_K投影の同期を削減](reports/v0.45/benchmarks/glimmer-decode-20261226/README.md)。[FFNでの重みの先読み](reports/v0.45/benchmarks/glimmer-ffn-20261226/README.md)を[Q4_K・Q5_Kの投影に広げ、小規模なQ6_Kもまとめて処理](reports/v0.45/benchmarks/glimmer-projections-20261226/README.md)する。|同上|
|Glimmerの長文処理|32,768位置以降の[AttentionとDFlash2の照合幅を調整](reports/v0.45/benchmarks/glimmer-long-20261226/README.md)。GGUFのDFlash2で1系列・温度0のとき、[先頭の別候補](reports/v0.45/benchmarks/glimmer-first-20261227/README.md)とその続きを[幅を自動選択して照合](reports/v0.45/benchmarks/glimmer-tree-20261227/README.md)する。|Unsloth・CHiPSで確認。[追加試作12版](reports/v0.45/benchmarks/glimmer-five-20261227/README.md)は未採用。|
|拡張の思考区間|拡張API 0.3.146に `SetRunnerThinking` を追加。拡張が判定した区間をサンプラーに伝える。|Glimmerの通常生成とDFlash2|

### 実装と運用の適用範囲（初期統合時）

|対象|方針|公式との差と判断理由|
|---|---|---|
|Q/IQ/Q2_0、Q5_0 expert|調整|公式の行間隔とdownの並べ替えに合わせた。Flash-Nextの幅640で使うIQ形式・Q2_0・Q5_0、外部IQ4_XSのQ4_K downには追加の復号と空タイル処理が要る。書き込み先が異なる経路は一括で並べ替えない。|
|HCの層別形式判定|継続|形状だけで全層の精度を決めると混在重みに対応できない。HC幅は形状、正規化後のF16利用は次の層が受け取れる形式で決める。|
|HC/GDNのF16入力再利用|調整|公式の幅に余白を加えたF16行を優先する。連続行を読む分離GDNや独自投影では行間隔を確認し、詰め直す場合はFP32を残す。外部StagesとLoRA用の入力も保つ。|
|単一トークンARのGDN|継続|全要求が非投機かつ1トークンの場合だけセッション別に更新する。過去に[Flash-Next 8並列](internal/reviews/v0390/gdn-ar-c8-speed.ja.md)と[Qwen4の6・2並列](internal/reviews/v0420/gdn-ar.ja.md)で状態差が出た。投機検証は別経路。|
|Prefillの512トークン分割|公式|`src/runtime/sched/policy.hpp` の `kPrefillUnitTokens` と公式の割り当て判断を使う。競合や保存位置によって分割される。2,048トークンを一括で処理する場合もあり、expert幅512とは無関係。|
|Q4_Kの丸め順序|継続|`qwen4exp_mmq/mmq.hpp` でスケール積と2回の積和の丸めを固定する。公式の分割判断だけでは[タイル幅による数値差](internal/models/qwen4-35b-a3b/orca-mix-33g/CAUSE.ja.md)を防げない。|
|BF16 HC・PLEの積和|公式|`rocm/blaslt.cpp` の固定順のBF16積和を使う。旧アドレス判定は復活させない。|
|PrefillのHC残差|調整|Qwen4の標準Stagesで幅の広い処理にBF16を使う。通常とTPペアで同じ条件を使い、外部フックやFlash-NextではFP32の入力を残す。|
|残差精度と継続キャッシュ|継続|公式の保存形式は21。BF16残差を使うときだけ `prefill_residual=bf16` を識別に含める。外部PLEも内容識別値を区別し、条件の違う履歴を混用しない。|
|浮動小数点重み|調整|公式のBF16可逆圧縮C12と投影を優先する。Flash-Nextの混在スタックはF16・BF16と既に量子化された重みを区別し、必要な転送だけを補う。|
|GGUF・量子化の読み込み|継続|非負の符号付き整数配列を受け、負値は拒否する。公式MXFP4（型39）と独自Q2_0（型42）を区別する。独自の混在形式に必要な行サイズ・CPU復号・モデル判定を残す。|
|外部PLE|調整|Flash-NextとQwen4-35B-A3Bの `serve` で `--ple-model` を受け取る。Qwen4は[表を分離したGGUF](internal/reviews/v0450/README.ja.md#qwen4の外部engram)にも対応。外部表の識別値をディスクキャッシュに含める。別のWeightSourceとの二重指定は拒否する。|
|拡張API|調整|公式0.3.138にフォークの既存7記録を重ねた0.3.145。公開traitsだけではIQ4_XS演算の登録と区間別温度の能力通知を代替できない。登録なしでは対応しない組み合わせを選ばない。|
|Q6_K出力のMTP|調整|公式のヘッド選択・検証・再計算を使う。Flash-Nextで元のQ6_Kを維持してドラフト語彙だけをQ4_K化する経路とsketchを残す。|
|DFlash2|調整|公式のBF16埋め込み・Q6_K直接参照・形式別読み出しに合流。IQ4_XS埋め込みとQ8_0ドラフトを追加。外部WeightSource一律拒否を廃止し、公式 `DraftHead` と実際の形式・幅で判定する。|
|DFlash2の継続状態|調整|公式の選別済み出力から全logitsを得る処理に合わせる。ドラフトの有効窓・復元待ち行・LoRA識別の保存と、先にドラフトが進んだ失敗時の巻き戻し・無効化を維持する。|
|Prefillと短い末尾|公式|公式の処理段階とSSM境界処理を使う。短い末尾もPrefillとして扱い、広い投影でF16を使えるかは別に判定する。|
|WSLのデコード|調整|WSLかつFlash-Next形状に限り、グラフ再生の遅延回避のため直接実行する。公式のグラフ作成・再利用とドラフト提案に同じ条件を渡す。起動環境の `AMD_SERIALIZE_COPY=2` は変更しない。|
|共有expert並行化・校正|調整|公式の共有expertとLoRA処理を使う。入力の詰め直しが共有側の読み取りと重なる場合は並行実行を避ける。別ストリームのデコード先読みはグラフ利用と校正結果を条件にする。|
|raw prompt整列checkpoint|継続|パス途中で保存できるときだけ整列位置を指定して見積もり、分割保存は現在の容量を使う。予約できない場合の余計な分割を避ける。|
|メモリ圧力と断片化|継続|公式の容量計画・キャッシュ退避を使う。WSLでエクスポート可能でもCPUから書けない場合の判定、ホスト空き下限、ROCmの予約領域末尾の未割り当てガードを残す。|
|日本語ASR|継続|単一 `model.safetensors` を優先し、なければ2分割を使う。重み共有が有効で出力重みがない場合のみ入力埋め込みを使う。公式の音声演算を使用し、通常の別イメージ運用は変更しない。|
|Windows CIの依存取得|継続|公式のジョブ構成に、Ninja再試行、ccacheのRelease取得とSHA-256照合、vcpkg再試行と代替取得を残す。vcpkgのSHA-512検証は有効。Windows実行は未確認。|
|思考・回答の温度切り替え|調整|起動時 `--thinking-temperature`、要求別 `thinking_temperature`、`/props` を公式のRust解析・起動・APIに接続。0〜2を受け、未指定・nullは既定を継承し、0も上書き値として扱う。区間をまたぐ抽選、制約、ドラフト、TP=2に反映する。|

### ビルド・登録・検査

|対象|方針|公式との差と判断理由|
|---|---|---|
|外部ライブラリの初期化|継続|IQ4_XS演算のコールバック登録に組み込みライブラリ用 `INITIALIZER` が必要。通常の共有モジュールには適用しない。|
|gfx1151とROCm 10.1|継続|HIPコンパイルでVOPDを抑止。共有ライブラリと拡張にも渡し、外部拡張側の追加指定は共通指定がない場合に限る。コンパイラー更新時に再評価する。|
|Flash-NextのPR検査|調整|廃止された `cmake/Checks.cmake` の独自リストを除去。公式のモデル別宣言に起動、継続、DFlash2、RoPEを追加。共通テストを参照し、混在形式、GDN、外部PLE、MTPの追加検査を残す。|
|従来のDFlash|廃止|Qwen 27B用の独自共通ライブラリと未使用の候補打ち切りを廃止。利用者は27Bだけで、公式の `src/models/qwen/hip/dflash` で足りる。27Bの機能は維持。Flash-NextとQwen4は別の `qwen4exp_engine` を使う。|

## 別ブランチで検証する外部拡張

[NemoSand](internal/models/nemochonk-nano/nemosand/README.md)は通常構成と分けて管理します。[v0.45への統合時点の点検](internal/reviews/v0450/README.ja.md#nemosand)の後、専用ブランチで外部モジュールを拡張API 0.3.146へ移植しました。[NemoSand v0.2.1の反映内容と検査結果](internal/models/nemochonk-nano/nemosand/V045.ja.md)を参照してください。Gufo更新時は次の5項目を確認します。

|確認対象|更新時に見る差分|
|---|---|
|NemoChonk Nano|モデル構造、ブロック1の残差と正規化、語彙・制御ID、分割と並列の行順。外部版のパッチが前提とする位置や演算が変わっていないか。|
|拡張SDKと登録|拡張API、公開ヘッダー、CMake、ホストとSDKのビルドID、標準版の内蔵有無と同名モジュールの置換条件。|
|サンプラーとMTP|起動既定と要求上書き、思考への再突入、ツール移行、先読み・提案・採択・棄却・補正で区間を進める時点。開始記号に対応しない終了記号の扱いも確認する。|
|キャッシュと復元|確定した履歴の引き継ぎ、候補の破棄、並列枠の分離、RAM・ディスク復元、資産や注入条件を変えたときのキャッシュ識別。Linuxでは[Engram表の先読み抑制](reports/v0.45/benchmarks/nemosand-readahead-20261228/README.md)を `assets.cpp` と実行時の `VmFlags`（`rr`）で確認する。[Engramの並列読み込み](reports/v0.45/benchmarks/nemosand-gather-20261229/README.md)では同じキャッシュ位置の処理順を保ち、推定ミスが4行以下なら直列に戻す。衝突時の値とヒット数、初見・再読の待ち時間を確認する。|
|履歴転送と生成時の読込|[128Kの追加比較](reports/v0.45/benchmarks/nemosand-gather-20261229/four.ja.md)。外部版で転送単位を2,048行にし、スロットごとの転送枠を予約したときは最大16件をまとめて保全。履歴識別子の行数、1 MiBの上限、末尾と分岐の復元を確認する。行取得は同じ位置での順序を保ち、単独生成では最初のブロックと並行する。エラー時の回収、投機照合、温度ごとの本文を確認する。|
|思考強度と再利用|[履歴準備ツール](../external/gufo-nemosand/tools/prepare_effort.py)。異なる強度の履歴を混ぜず、切り替え先の共通入力を必要な場合だけ別途計算する。保存禁止の要求、準備費用、切り戻しと出力一致を確認する。|
|本家への合流|NemoChonkでのEngram対応、注入位置、思考・回答別の強度と閾値、温度制御を比較する。標準機能で代替できる範囲と、なお必要な差分を分けて記録する。|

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

**Q38FN（Flash-Next）は保守のみ。新規の高速化や機能追加は行わない。**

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

**v0.45での判断**　外部ライブラリと登録関数は継続。公式のF16の行間隔、並べ替え、検証バッチに合わせて呼び出し側を調整した。以下の実測はすべて過去版で、今回の速度や数値一致は未確認。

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
| 過去の測定 | [v0.42の定例ベンチ](reports/v0.42/benchmarks/v0420-review-20261217/report.ja.html)にOrca・Unslothのv0.41とv0.42の値を掲載する。 |

[改修コミットと検査結果](internal/models/qwen4-35b-a3b/ORCA-INTEGRATION.ja.md) · [定例ベンチ](internal/models/qwen4-35b-a3b/benchmark-20261207/report.ja.html)

[v0.43の実モデル検査](internal/reviews/v0430/README.ja.md#再点検後の実モデル結果)では両モデルの8並列と入力キャッシュ復元が一致した。Unslothでは生成済みの状態から続けた出力と、履歴を全文入力し直した出力に[改修前から差が残る](internal/reviews/v0430/README.ja.md#unslothで残る差)。

## 関連資料

- [v0.45の統合・検証記録](internal/reviews/v0450/README.ja.md)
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

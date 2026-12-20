# カスタム台帳

ToR-O3版Gufo v0.43.0のカスタムと適用条件を示します。公式版との違い、採否の理由、検査範囲は[統合・検証記録](internal/reviews/v0430/README.ja.md)にまとめています。

## v0.43.0で使うカスタム

ToR-O3/gufo の main（1c64223e）から引き継いだ19項目とOrca用の外部拡張を、公式 v0.43.0（b4ffa663）との差分で見直しました。公式と同じ処理も、次の統合で独自パッチを重ねないように明記します。[次回、独自処理を外す条件と検査内容](internal/reviews/v0430/README.ja.md#台帳で見直した範囲と次の判断)も併記しました。

### 実装と運用の適用範囲

|対象|方針|実装|
|---|---|---|
|Q/IQ/Q2_0、Q5_0 expert|調整|公式のQ5_1・Q8_0・Q5_K・Q6_Kのdown並べ替えを幅512と640で使い、Flash-NextのQ5_0・IQ4_NL・Q2_0では幅640で最大640スロットまでexpert順に並べる。経路選択と書き戻しで同じ条件を使う。|
|HCの層別形式判定|調整|HCの幅は形状で、F16正規化の可否は次に入力を受け取る層の重みで判断する。2台でPrefillを分担する経路も同じ形状判定を使う。|
|HC/GDNのF16入力再利用|調整|標準Stagesで共有可能なF16入力を再利用する。外部StagesのFP32入力とバッファの重なり検査を維持し、LoRA適用時は必要な入力を確保する。|
|単一トークンARのGDN|継続|全員が1トークンの非投機生成ならGDNをセッション別に計算する。[Flash-Next 8並列](internal/reviews/v0390/gdn-ar-c8-speed.ja.md)・[Qwen4 Orca 6並列とUnsloth 2並列](internal/reviews/v0420/gdn-ar.ja.md)。|
|Prefillの512トークン分割|公式を使用|待っている短い入力や状態保存があるとき、公式スケジューラが1回分を最大512トークンに制限する。2,048トークンを一括で処理する場合もある。expertの幅512とは別の値。|
|Q4_Kの丸め順序|継続|共通の `qwen4exp_mmq/mmq.hpp` でスケール積と2回の積和の丸めを明示する。分割位置で出力が変わった[原因と対照試験](internal/models/qwen4-35b-a3b/orca-mix-33g/CAUSE.ja.md)を参照。|
|BF16 HC・PLEの積和|重複を撤去|公式 `rocm/blaslt.cpp` が両モデルのPLE key/value投影を固定順で計算する。PLEバッファのアドレスで同じカーネルを直接呼ぶ分岐を削除。|
|PrefillのHC残差|モデルの指定に追従|Orca固有のFP32固定を撤去。標準StagesのQwen4は幅の広い演算でBF16を使う。通常のパスと2台用のペア処理で判定を共有する。Flash-Nextと独自StagesはFP32を維持。|
|残差精度と継続キャッシュ|追加|BF16を使うモデルの保存識別子に `prefill_residual=bf16` を加える。旧FP32キャッシュは削除せず再利用を避ける。Flash-Nextの識別子は従来どおり。|
|浮動小数点重み|調整|公式のBF16可逆圧縮（C12）と投影処理を使い、Flash-Next専用の重み転送と量子化も保持する。|
|GGUF・量子化の読み込み|継続|Qwen4とFlash-Nextが共有する設定の符号なし配列項目で負値を拒否し、非負の符号付き整数配列も受け取る。Q2_0の18バイトブロックと復号処理を保持。|
|外部PLE|継続|Flash-Nextの `--ple-model` で本体と外部テーブルのメタデータを照合し、WeightSourceで寿命を管理する。外部ファイルの識別値をキャッシュに含める。公式の低速ストレージ対策と併用。|
|拡張API|調整|公式の変更記録と追加形式・外部PLEの契約を合わせて0.3.118。制約付き複数トークン生成と温度切り替えの対応可否を個別に伝える。|
|Q6_K出力のMTP|調整|公式の単入力Q6_K投影と複数セッションの処理を使う。Flash-Nextのドラフト語彙投影、MMQとsketchの条件を保つ。|
|DFlash2|調整|公式の先読みとメタデータ表示を採用する。Flash-NextのIQ4_XS埋め込み、Q6_K出力、Q8_0ドラフトを維持し、グラフ使用可否を提案処理にも渡す。|
|DFlash2の継続状態|調整|ターゲットより先にドラフトが進んだバッチの失敗時は抽選・検索状態を巻き戻し、壊れた継続状態の再利用を防ぐ。保存サイズにはLoRA識別情報を含め、DFlash2には通常のAR用コスト見積もりを流用しない。|
|Prefillと短い末尾|公式を使用|処理段階でPrefillを区別する。広い投影でのF16再利用は別に判定し、SSMの境界処理は公式の共通実装を使う。|
|WSLのデコード|継続|WSLでFlash-Nextの形状に該当するときだけGPUグラフを無効化する。Qwen4まで一律に無効化しない。転送同期の `AMD_SERIALIZE_COPY=2` は起動環境の設定。|
|共有expert並行化・校正|調整|混在形式のMoEと共有expertの校正を維持し、共有expertのgate/upにも公式のLoRAを適用する。デコード時の別ストリーム先読みはGPUグラフ使用時に限る。[WSLでの切り分け](internal/reviews/v0400/external-ple-decode.ja.md)。|
|raw prompt整列checkpoint|継続|パス途中で保存できる場合は整列位置を指定して容量を見積もる。分割して保存する場合は現在状態の容量を使う。予約できなければ追加の分割を行わない。|
|メモリ圧力と断片化|調整|公式のcgroup制限下のGTT見積もりとセッション数調整を使う。ホスト空き容量の下限、WSLでCPUからのマッピング可否とエクスポート可否を分ける判定、VMMの末尾ガードを保つ。|
|日本語ASR|継続|単一の `model.safetensors` があれば優先し、なければ2分割版を使う。重み共有が有効で出力重みが欠けた場合だけ入力埋め込みを使う。公式の入力サンプルレート処理と話者・時刻付き応答を取り込む。ASRは別イメージで運用する。|
|Windows CIの依存取得|継続|Ninjaの再試行、GitHub Release経由のccache取得とSHA-256照合、vcpkg初期化の再試行とアーカイブ取得の代替経路を維持する。vcpkgのSHA-512検証は有効。|
|思考・回答の温度切り替え|調整|起動時の `--thinking-temperature` と要求別の `thinking_temperature` を0～2で受け、指定時は `/props` にも出す。MTP候補とバッチ計画で思考境界を扱う。TP=2では思考区間がある場合に指定値も相手側に送る。|

### ビルド・登録・検査で維持する差分

|対象|適用範囲と理由|
|---|---|
|外部ライブラリの初期化|組み込みライブラリ用の `INITIALIZER` でOrcaの演算を登録する。Gufo本体への組み込みビルドが必要。通常の共有モジュールには適用しない。|
|gfx1151とROCm 10.1|共有ライブラリと拡張を含むHIP翻訳単位でVOPD命令生成を抑止する。コンパイラ更新時に必要性を再評価する。|
|Flash-NextのPR検査|継続レイアウト、DFlash2方針、RoPE拡張、起動オプションの4件を `cmake/Checks.cmake` に追加。共通 `qwen4exp_*` の変更はDevlabでFlash-NextとQwen4の両方に割り当てる。|
|従来のDFlash|旧Qwen 27B用の処理を `src/families/qwen/dflash` に置き、モデル側から接続する。Flash-NextのDFlash2とは検査対象を分ける。|

## Flash-Nextと共通エンジン

Flash-Nextのモデル登録、形状、MTPコスト表はモデル拡張に置き、推論と継続キャッシュをQwen4と同じ `qwen4exp` エンジンに接続します。

| 対象 | 共通エンジンでの扱い |
|---|---|
| 内蔵・外部PLE | 内蔵テーブルを既定とし、外部テーブルは `--ple-model` で指定する。外部ファイルの識別値をディスクキャッシュキーに含める。 |
| 並列AR | Flash-NextとQwen4で全リクエストが単一トークンの非投機生成なら、GDNの状態更新をセッション別に実行する。 |
| DFlash2 | IQ4_XS埋め込み、Q6_K出力、Q8_0ドラフトを扱う。復元時にターゲットとドラフトの状態を同じトークン位置へ戻す。 |
| 量子化・Prefill | Flash-Nextの形状でQ/IQ形式、HC/GDNのFP16入力再利用、BF16積和の順序を使う。Qwen4向けIQ4_XS gate/upはOrca用拡張が扱う。 |
| WSL | Flash-Nextのデコードをeagerで実行し、重みの先読みはGPUグラフを使う場合に限る。 |

[Flash-Nextの旧版との実機比較](internal/reviews/v0400/flash-next-shared-engine.ja.md)

## Qwen4-35B-A3B Orca Mix-33G

| 対象 | カスタム |
|---|---|
| 読み込み | Orcaの前半24層で使うIQ4_XS expertは、外部演算が登録済みで、同じ層のgate/upがともにIQ4_XSかつ形状が2,048×512×256のときに受け付ける。 |
| GPUでのexpert振り分け | Qwen4の標準Stagesで対応するWMMA経路に限り、Orca・UnslothともにGPU上でタイル一覧を作る。対応しない経路ではCPUへ件数を戻す。空き枠の -1 はQ8演算がexpert番号を読む前に除外する。 |
| OrcaのPrefill | gate/upをWMMA化してSwiGLUを融合し、FP16行をdownに渡す。expertごとの行数が16以下なら小さいタイルを使う。 |
| 分割時の出力 | 公式の分割制御とBF16 PLE積和、独自のQ4_K丸めを併用する。PrefillのHC残差はUnslothと同じBF16。 |
| 並列MTP検証 | Prefillの残差とは独立に、OrcaのIQ4_XS gate/upを既存の外部FP32経路で実行する。Flash-Next向けのQ8_1を使う共有演算はOrcaのgate/upから外す。[実機比較](internal/reviews/v0410/README.ja.md#orcaの468並列mtpで出力が分岐した原因) |
| 過去の測定 | [v0.42の定例ベンチ](benchmark/reports/v042/report.ja.html)にOrca・Unslothのv0.41とv0.42の値を掲載する。 |

[改修コミットと検査結果](internal/models/qwen4-35b-a3b/ORCA-INTEGRATION.ja.md) · [定例ベンチ](internal/models/qwen4-35b-a3b/benchmark-20261207/report.ja.html)

[v0.43の実モデル検査](internal/reviews/v0430/README.ja.md#再点検後の実モデル結果)では両モデルの8並列と入力キャッシュ復元が一致した。Unslothでは生成済みの状態から続けた出力と、履歴を全文入力し直した出力に[改修前から差が残る](internal/reviews/v0430/README.ja.md#unslothで残る差)。

## 関連資料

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

# カスタム台帳

ToR-O3版Gufo v0.43.0のカスタムと適用条件を示します。公式版との違い、採否の理由、検査範囲は[統合・検証記録](internal/reviews/v0430/README.ja.md)にまとめています。

## v0.43.0で使うカスタム

ToR-O3/gufo の main（1c64223e）を基準に、19項目とOrca用の外部拡張を確認しました。

|対象|方針|実装|
|---|---|---|
|Q/IQ/Q2_0、Q5_0 expert|調整|公式のQ5_K・Q6_Kを幅512と640で使い、Flash-NextのQ5_0・IQ4_NL・Q2_0では幅640で最大640スロットまでexpert順に並べる。経路選択と書き戻しで同じ条件を使う。|
|HCの層別形式判定|調整|HCの幅は形状で、F16正規化の可否は次に入力を受け取る層の重みで判断する。2台でPrefillを分担する経路も同じ形状判定を使う。|
|HC/GDNのF16入力再利用|調整|標準Stagesで共有可能なF16入力を再利用する。外部StagesのFP32入力とバッファの重なり検査を維持し、LoRA適用時は必要な入力を確保する。|
|単一トークンARのGDN|継続|全員が1トークンの非投機生成ならGDNをセッション別に計算する。[Flash-Next 8並列](internal/reviews/v0390/gdn-ar-c8-speed.ja.md)・[Qwen4 Orca 6並列とUnsloth 2並列](internal/reviews/v0420/gdn-ar.ja.md)。|
|BF16 HC/PLE|公式を使用|公式の幅非依存の積和処理を使う。OrcaのIQ4_XS経路は分割境界での計算順を保つため残差をFP32で保持する。|
|浮動小数点重み|調整|公式のBF16可逆圧縮（C12）と投影処理を使い、Flash-Next専用の重み転送と量子化も保持する。|
|外部PLE|継続|WeightSourceで外部テーブルの寿命を管理し、重みの識別値をキャッシュに反映する。公式の低速ストレージ対策と併用する。|
|拡張API|調整|公式の変更記録と追加形式・外部PLEの契約を合わせて0.3.118。制約付き複数トークン生成と温度切り替えの対応可否を個別に伝える。|
|Q6_K出力のMTP|調整|公式の単入力Q6_K投影と複数セッションの処理を使う。Flash-Nextのドラフト語彙投影、MMQとsketchの条件を保つ。|
|DFlash2|調整|公式の先読みとメタデータ表示を採用する。Flash-NextのIQ4_XS埋め込み、Q6_K出力、Q8_0ドラフトを維持し、グラフ使用可否を提案処理にも渡す。|
|DFlash2の継続状態|調整|ターゲットより先にドラフトが進んだバッチの失敗時は抽選・検索状態を巻き戻し、壊れた継続状態の再利用を防ぐ。保存サイズにはLoRA識別情報を含める。|
|Prefillと短い末尾|公式を使用|処理段階でPrefillを区別する。広い投影でのF16再利用は別に判定し、SSMの境界処理は公式の共通実装を使う。|
|WSL eager|継続|WSLで採用している転送条件と AMD_SERIALIZE_COPY=2 を保持する。|
|共有expert並行化・校正|調整|混在形式のMoEと共有expertの校正を維持し、共有expertのgate/upにも公式のLoRAを適用する。デコード時の別ストリーム先読みはGPUグラフ使用時に限る。[WSLでの切り分け](internal/reviews/v0400/external-ple-decode.ja.md)。|
|raw prompt整列checkpoint|継続|split-only adapterの現在状態から整列位置を保存する。|
|メモリ圧力と断片化|調整|公式のcgroup制限下のGTT見積もりとセッション数調整を使う。ホスト空き容量の下限、WSLのCPUマッピング判定、VMMの末尾ガードを保つ。|
|日本語ASR|継続|単一safetensorsと入出力の重み共有を維持する。公式の入力サンプルレート処理と話者・時刻付き応答を取り込む。ASRは別イメージで運用する。|
|Windows CIの依存取得|継続|公式のccache検証とHIP起動に合わせ、Windows製品ビルドのvcpkgアーカイブ取得補修を残す。|
|思考・回答の温度切り替え|調整|起動時の既定値と要求単位の指定を維持する。MTPの各候補とバッチ計画で思考境界を扱う。TP=2では思考区間がある場合に指定値も相手側に送る。|

gfx1151向けのHIPビルドは、固定したROCm 10.1コンパイラのVOPD命令生成を抑止します。対象は共有ライブラリと拡張を含むHIP翻訳単位です。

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
| 読み込み | Gufoと同時にビルドする外部拡張で、Orcaの前半24層のIQ4_XS expertを扱う。 |
| Prefill | gate/upをWMMA化してSwiGLUを融合し、FP16行をdownに渡す。GPUでexpertタイル一覧を作り、16行以下では小さいタイルを使う。 |
| 分割時の出力 | 512トークンの分割を使用し、Q4_KとBF16 PLEの積和を固定順に揃える。 |
| 並列MTP検証 | OrcaのIQ4_XS gate/upを既存の外部FP32経路で実行する。Flash-Next向けのQ8_1を使う共有演算はOrcaのgate/upから外す。[実機比較](internal/reviews/v0410/README.ja.md#orcaの468並列mtpで出力が分岐した原因) |
| 過去の測定 | [v0.42の定例ベンチ](benchmark/reports/v042/report.ja.html)にOrca・Unslothのv0.41とv0.42の値を掲載する。 |

[改修コミットと検査結果](internal/models/qwen4-35b-a3b/ORCA-INTEGRATION.ja.md) · [定例ベンチ](internal/models/qwen4-35b-a3b/benchmark-20261207/report.ja.html)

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

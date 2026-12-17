# カスタム台帳

このforkのv0.42.0統合版で使うカスタムと、各項目を残した形を示します。取り込みと検査の範囲は[版別の検証記録](internal/reviews/v0420/README.ja.md)にまとめています。

## v0.42.0で使うカスタム

棚卸しは、起動時の温度設定を含むToR-O3のv0.41.0 main（a7ac5d52）を基準にしています。

|対象|方針|実装|
|---|---|---|
|Q/IQ/Q2_0、Q5_0 expert|調整|Flash-NextとOrcaで使う量子化を共通エンジンに残す。公式のQ5_K・Q6_KとIQ4_XSの両方を扱い、GPUでの振り分けエラーも検出する。|
|HCの層別形式判定|継続|HCの重み形式を実際に使う層ごとに判定する。|
|HC/GDNのF16入力再利用|調整|共有できるF16入力を再利用し、外部Stagesへ渡すFP32入力とalias guardを保持する。ネイティブ投影後にもLoRAの加算処理を通す。|
|単一トークンARのGDN|Qwen4にも適用|全員が1トークンの非投機生成ならGDNをセッション別に計算する。[Flash-Next 8並列](internal/reviews/v0390/gdn-ar-c8-speed.ja.md)・[Qwen4 Orca 6並列とUnsloth 2並列](internal/reviews/v0420/gdn-ar.ja.md)。|
|BF16 HC/PLE|上流に統合|同じ順序で積和する公式の幅非依存BF16経路に移す。OrcaのIQ4_XS経路では分割時の同値性を優先し、残差を従来のFP32で保持する。|
|浮動小数点重み|調整|公式のBF16→F16投影を取り込む。Flash-Next固有のGPUアップロード・ネイティブ量子化ルートを維持する。|
|外部PLE|継続|WeightSourceによる所有権、外部重みの寿命とキャッシュ識別を保持する。|
|拡張API|調整|追加形式・外部PLEの契約記録を保持し、公式の0.3系列と統合し、公開ヘッダーの依存一覧を0.3.99で再生成。制約付き複数トークン生成と温度切り替えの対応可否を個別に伝える。|
|Q6_K出力のMTP|調整|公式のドラフト語彙投影とMMQにQ6_Kを接続し、使用条件とsketchを維持する。|
|DFlash2|調整|Qwen4とFlash-Nextで公式の形状別実装を使う。Flash-NextのIQ4_XS埋め込み、Q6_K出力、Q8_0ドラフトを接続する。27Bは従来のQwenエンジンを使う。|
|DFlash2の継続状態|調整|公式のLoRA識別情報を含めて保存サイズを計算する。ドラフトの追加状態を復元し、外部PLEの指紋も維持する。|
|Prefillと短い末尾|上流に統合|行数だけでPrefillを推定する分岐を廃止。処理段階で判定し、広い投影のF16再利用だけを独立に判断する。|
|WSL eager|継続|WSLで採用している転送条件と AMD_SERIALIZE_COPY=2 を保持する。|
|共有expert並行化・校正|調整|混在形式のMoE epilogueと共有expertの校正を使用する。デコード中の重みの別ストリーム先読みはGPUグラフを使える経路で有効にする。[WSLでの切り分けと再測定](internal/reviews/v0400/external-ple-decode.ja.md)。|
|raw prompt整列checkpoint|継続|split-only adapterの現在状態から整列位置を保存する。|
|メモリ圧力と断片化|調整|host floorを保持。公式の再読み込み抑制と、WSL用のCPUマッピング判定・VMM末尾ガードを現行のHIP層にまとめる。|
|日本語ASR|調整|公式の音声処理・バッチデコード・逐次テキスト更新を採用。単一safetensorsと、入力埋め込みを出力にも使う日本語モデルの読み込みを保持する。|
|Windows CIの依存取得|調整|ccacheは公式の取得・検証・HIP起動に合わせる。Windows製品ビルドのvcpkgアーカイブ取得補修は維持する。|
|思考・回答の温度切り替え|調整|起動時の既定値と要求単位の指定を両立し、チャット経路でも思考開始を判定する。`thinking_temperature`を共通リクエストとサンプラーに保持し、MTPも候補ごとの思考状態を使う。|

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
| 測定 | [v0.42の定例ベンチ](benchmark/reports/v042/report.ja.html)にOrca・Unslothのv0.41とv0.42の値を掲載する。 |

[改修コミットと検査結果](internal/models/qwen4-35b-a3b/ORCA-INTEGRATION.ja.md) · [定例ベンチ](internal/models/qwen4-35b-a3b/benchmark-20261207/report.ja.html)

## 関連資料

- [v0.42の統合・検証記録](internal/reviews/v0420/README.ja.md)
- [v0.42のレポート一覧](reports/v0.42/README.md)
- [v0.41の統合・検証記録](internal/reviews/v0410/README.ja.md)
- [v0.40の統合・検証記録](internal/reviews/v0400/README.ja.md)
- [v0.39の構築・Rust移行とカスタムの棚卸し、3件の回帰検査の結果](internal/reviews/v0390/build-rust-audit.ja.md)
- [v0.39.0の採否・実機検証](internal/reviews/v0390/README.ja.md)
- [v0.38.1の採否・実機検証](internal/reviews/v0381/README.ja.md)
- [バージョン別レポート](reports/README.md)
- [共通ベンチ方針](benchmark-policy.md)

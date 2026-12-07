# カスタム台帳

このforkのv0.40.0候補で使うカスタムと、各項目を残した形を示します。取り込みと検査の範囲は[版別の検証記録](internal/reviews/v0400/README.ja.md)にまとめています。

## v0.40.0で使うカスタム

方針はv0.39.0の運用版を基準にしています。

|対象|方針|実装|
|---|---|---|
|Q/IQ/Q2_0、Q5_0 expert|調整|追加形式の演算を維持。Q2_0の64要素・18バイトを公式GGUFのブロック表に追加し、利用側も公式の行サイズ計算を使う。|
|HCの層別形式判定|継続|HCの重み形式を実際に使う層ごとに判定する。|
|HC/GDNのF16入力再利用|継続|共有できるF16入力を再利用し、外部Stagesへ渡すFP32入力とalias guardを保持する。|
|Flash-Next単一トークンARのGDN|継続|並列バッチ内の全項目が1トークンの非投機生成なら、GDNをセッション別に計算する。[8並列の速度・回答照合](internal/reviews/v0390/gdn-ar-c8-speed.ja.md)。|
|BF16 HC/PLE|継続|HCとPLEの丸め順序を固定し、公式のBF16演算につなぐ。|
|浮動小数点重み|継続|重み形式と構造に応じてGPUへアップロードする。|
|外部PLE|継続|WeightSourceによる所有権、外部重みの寿命とキャッシュ識別を保持する。|
|拡張API|調整|追加形式・外部PLEの契約記録を保持し、公式の0.3系列と統合し、公開ヘッダーの依存一覧を再生成。|
|Q6_K出力のMTP|継続|Q6_K→Q4_K変換の適用条件を保持し、公式のsketchで候補を選ぶ。|
|Flash-Nextと27BのDFlash2|調整|Flash-Nextは公式のブロック提案・適応幅・並列検証を採用。IQ4_XS埋め込み、Q6_K出力とQ8_0ドラフトに対応。27Bは従来のQwen共通実装を使う。|
|DFlash2の継続状態|調整|HTTPキャッシュと直接スナップショットに公式のドラフトウィンドウを使う。遅延GDN状態は保存・複製の前に具体化する。|
|WSL eager|継続|WSLで採用している転送条件と AMD_SERIALIZE_COPY=2 を保持する。|
|共有expert並行化・校正|調整|混在形式のMoE epilogueと共有expertの校正を使用する。デコード中の重みの別ストリーム先読みはGPUグラフを使える経路で有効にする。[WSLでの切り分けと再測定](internal/reviews/v0400/external-ple-decode.ja.md)。|
|raw prompt整列checkpoint|継続|split-only adapterの現在状態から整列位置を保存する。|
|メモリ圧力と断片化|調整|host floorを保持。公式の状態ページ修正と、WSL用のCPUマッピング判定・VMM末尾ガードを現行のHIP層にまとめる。|
|日本語ASR|継続|単一safetensorsと、入力埋め込みを出力にも使う日本語モデルの読み込みを保持する。|
|Windows CIの依存取得|調整|Windows製品ビルドのccache・vcpkg取得補修を維持。単体拡張の検査から、上流が使用をやめたvcpkgの取得補修を外す。|

gfx1151向けのHIPビルドは、固定したROCm 10.1コンパイラのVOPD命令生成を抑止します。対象は共有ライブラリと拡張を含むHIP翻訳単位です。

## Flash-Nextと共通エンジン

Flash-Nextのモデル登録、形状、MTPコスト表はモデル拡張に置き、推論と継続キャッシュをQwen4と同じ `qwen4exp` エンジンに接続します。

| 対象 | 共通エンジンでの扱い |
|---|---|
| 内蔵・外部PLE | 内蔵テーブルを既定とし、外部テーブルは `--ple-model` で指定する。外部ファイルの識別値をディスクキャッシュキーに含める。 |
| 並列AR | Flash-Nextで全リクエストが単一トークンの非投機生成なら、GDNの状態更新をセッション別に実行する。 |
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
| 測定 | Qwen4はOrcaとUnslothの先行実測を保存。共通エンジンへのフォークカスタム移植と、統合版の回帰確認を追跡する。 |

[改修コミットと検査結果](internal/models/qwen4-35b-a3b/ORCA-INTEGRATION.ja.md) · [定例ベンチ](internal/models/qwen4-35b-a3b/benchmark-20261207/report.ja.html)

## 関連資料

- [v0.40の統合・検証記録](internal/reviews/v0400/README.ja.md)
- [v0.39の構築・Rust移行とカスタムの棚卸し、3件の回帰検査の結果](internal/reviews/v0390/build-rust-audit.ja.md)
- [v0.39.0の採否・実機検証](internal/reviews/v0390/README.ja.md)
- [v0.38.1の採否・実機検証](internal/reviews/v0381/README.ja.md)
- [バージョン別レポート](reports/README.md)
- [共通ベンチ方針](benchmark-policy.md)

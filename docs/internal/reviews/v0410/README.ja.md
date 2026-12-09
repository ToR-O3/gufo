# Gufo v0.41.0 の統合とカスタム棚卸し

2026年12月9日、ToR-O3 main `c61f9a0` に公式 v0.41.0 `06aea4c` を取り込んだ。起点にはOrca外部拡張、Flash-Next共通エンジン移植、思考・回答の温度切り替えが含まれる。[公式リリース](https://github.com/gufo-org/gufo/releases/tag/v0.41.0)

## 取り込み範囲

Orcaの開発時点ですでに上流 `c4724bfc` の共通エンジンを取り込んでいた。公式 v0.40.0 のツリーを起点に、fork側ですでに取り込んだパスの比較元を `c4724bfc` に合わせ、公式 v0.41.0 の差分を適用した。重複したFlash-Next専用推論ソースを削除し、モデル登録から共通エンジンへ接続する。

公式のQwen4用DFlash2、Q6_K expert、UD-Q8_K_XLのGPU経路、長文MTPの修正、DeepSeek V4.1 Flashへの移行、Rust 1.100.1の固定を取り込んだ。各カスタムの扱いは[カスタム台帳](../../../customizations.md)に記録した。

## 実装の照合

| 対象 | v0.41で確認する実装 |
| --- | --- |
| Orca Mix-33G | IQ4_XS gate/upの外部WMMAとSwiGLU融合、16行の小タイル、GPU上のタイル生成、FP16でのdown入力を維持。Q6_K downとQ8_0 gate/upは共通WMMA側に追加し、既存のQ4_K downは残す。[外部拡張](../../../../external/qwen4-routed-iq4) · [論理行の分割・振り分け](../../../../src/families/qwen/qwen4exp_engine/rocm/executor_layers.cpp) |
| 512トークン境界 | Orca向けのFP32残差と、幅に依存しない公式BF16積和を使用する。公式のBF16残差はQwen4の対応経路で有効にする。[エンジン](../../../../src/families/qwen/qwen4exp_engine/engine.cpp) · [BF16積和](../../../../src/families/qwen/qwen4exp_engine/rocm/blaslt.cpp) |
| Flash-Next・内蔵／外部PLE | WeightSource、層ごとのHC重み形式、F16入力再利用、外部PLEのアーティファクト指紋を保持する。[ランナー](../../../../src/families/qwen/qwen4exp_engine/runner.cpp) · [キャッシュ識別](../../../../src/families/qwen/qwen4exp_engine/continuation_identity.cpp) |
| Flash-Next・8並列AR | 全項目が非投機の単一トークンならFlash-NextのGDNをセッション別に実行する。[バッチ分岐](../../../../src/families/qwen/qwen4exp_engine/rocm/batch.cpp) |
| Flash-Next・MTP／DFlash2 | Q6_K出力ヘッドのMTP用変換を保持。DFlash2は公式の幅別カーネルにIQ4_XS埋め込み、Q6_K出力、Q8_0ドラフトを接続する。ドラフト指紋は公式形式へ統一する。旧版のDFlash2ディスクキャッシュは別キーになり、必要な接頭辞は再計算する。[DFlash2](../../../../src/families/qwen/qwen4exp_engine/dflash2.cpp) · [ヘッド量子化](../../../../src/families/qwen/qwen4exp_engine/rocm/draft_head.hip.cpp) |
| 思考・回答の温度 | リクエスト設定、思考終了の次トークンからの切り替え、MTPでの確率的検証の選択を維持する。[HTTP設定](../../../../src/serving/text/sampling_request.hpp) · [サンプラー](../../../../src/runtime/sampling/sampling.cpp) |
| ビルドとWSL | gfx1151のVOPD抑止、WSLでのFlash-Nextのeager実行（DFlash2の提案を含む）、ページのCPUマッピング判定を維持。Windowsのccacheは上流の起動方式、vcpkgはforkの取得補修を使う。[CMake](../../../../CMakeLists.txt) · [Windows CI](../../../../.github/workflows/windows-build.yml) |

## 検証

- WSL AlmaLinux-10、AMD Strix Halo gfx1151、ROCm 10.1、Rust 1.100.1で `gufo 0.41.0` を構築。拡張APIは `0.3.83`。Qwen、Flash-Next、Qwen4、Orca IQ4外部拡張を含む。
- CTest 40件が合格。HTTPの温度設定、サンプラーとMTP検証、Q6_Kのrouted WMMA、BF16 HC/PLEの演算、GDN、DFlash2の幅別演算とスナップショットコピー、外部PLEの指紋を確認した。
- Orca外部拡張のGPU試験が合格。2,048行をそのまま処理した場合と512＋1,536行に分けた場合で、IQ4_XSの投影結果がビット一致した。
- MTPヘッドは、旧テストがゼロスケールのコードをゼロにする仕様を期待していたため初回に失敗した。v0.41と同じGGMLの表現にCPU参照を合わせ、Q8_0とQ6_Kから変換したQ4_Kのバイト照合を通過した。幅変更、グラフ、無効なexpert振り分けの3検査も、合成モデルに層別ヘッド情報を設定して再検査し合格した。
- 温度比較ハーネスのPythonテスト3件、文書リンク、書式、拡張API、Rust ABI・ワークスペース、ソース配置、全拡張選択時とQwen系選択時のリンク構成を確認した。

実モデルについては、ローカルGGUFのヘッダーを照合した。統合版の生成・キャッシュ復元・速度の実モデル回帰は未実施。通常版はToR-O3 main `c61f9a0` のOrca Mix-33G、512K・4セッションで稼働中。

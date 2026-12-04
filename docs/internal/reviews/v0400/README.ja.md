# Gufo v0.40.0 の統合と検証

上流 v0.40.0（`37f2000f`）を、fork の v0.39.0 運用版（`e454b3cc`）に統合した。対象機は WSL AlmaLinux-10、AMD Strix Halo gfx1151、ROCm 10.1。対象モデルは ToR-O3 Ban32260 の UD-IQ4_XS。 [公式リリース](https://github.com/gufo-org/gufo/releases/tag/v0.40.0)

## 何を変更したか

- **Flash-Next の DFlash2**。上流が追加したブロック提案、要求ごとの検証幅、並列実行、文法制約、続きのキャッシュを採用した。旧版で 27B と共用していたドラフト実行器は 27B に残した。Flash-Next では公式の設定と Devlab のモデル登録を使う。
- **実モデルの量子化**。公式構成の Q8_0 ターゲット埋め込み・出力と Q4_K_M ドラフトを維持した。fork では Ban32260 の IQ4_XS 埋め込みと Q6_K 出力を元のブロック形式から読み、Q8_0 サイドカーの行列積を gfx1151 の WMMA で実行する。通常の MTP と同じターゲットを DFlash2 でも使える。
- **継続状態**。HTTP のコンポーネントキャッシュと直接保存の両方で、公式形式のドラフトのウィンドウを引き継ぐ。直前に復元したセッションを再度保存する場合と、prefill の途中で切り出した位置も扱う。
- **8並列 AR**。v0.39 で導入した単一トークン AR のセッション別 GDN を、v0.40 のバッチ分岐に移した。複数トークンの検証では公式のまとめた GDN 処理を使う。 [回避策の根拠](../v0390/v036-comparison.ja.md)
- **構築と運用**。上流の Rust CLI、Nix リリース製品、拡張登録を使い、外部 PLE をモデル登録から CLI に公開した。WSL のメモリ余裕、マッピング判定、HIP VOPD 回避、外部 PLE の重み寿命・キャッシュ識別を引き継いだ。 [カスタム台帳の全17項目](../../../customizations.md)

## 比較条件

前回の定例ベンチは v0.39.0 の `c322dc7a`。今回は同じターゲット、内蔵 PLE＋MTP、外部 Q8_0 PLE＋MTP、内蔵 PLE＋Q8_0 DFlash2 の3構成を使う。上流の定例設定ファイルは両タグで同一。公式が12月1日に報告した DFlash2 の比較は、Q4_K_XL ターゲットと Q4_K_M ドラフトによる別のワークロードである。 [公式の測定条件](https://github.com/gufo-org/gufo/blob/v0.40.0/docs/internal/models/qwen3.8-flash-next/BENCHMARKS.md)

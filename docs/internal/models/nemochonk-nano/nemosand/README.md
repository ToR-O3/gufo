# NemoSand 外部版

[v0.45の移植と実機検証](V045.ja.md)に、Gufo `f45028fe` とNemoSand v0.2.1の変更範囲、試験条件、結果を記録した。[組み立て方と設定](../../../../../external/gufo-nemosand/README.md)は現在の作業ツリーに対応する。

## v0.44 の凍結記録

以下は[凍結時点のブランチ](https://github.com/ToR-O3/gufo/tree/5d81a2e24c2c1ed1b6e5d72088fc4772c6b18d93)での経緯と再開計画。

**2026-12-26 JST に v0.44 の専用ブランチで凍結した。** 標準のNemoChonkを外部モジュールとして動かし、追加機能を切った状態で内蔵版と出力が一致した。思考と回答の温度切り替えも実機で試験した。DeepSeekのEngram表を使う試験は保存容量の確保まで保留する。通常イメージ・標準モデル・共通APIへの変更はない。

- [設計書](DESIGN.ja.md)に処理順、資産、設定、比較方法を記載した。
- [実機記録](RESULTS.ja.md)にEngram無効時の実測と、MTPで終了記号が回答に出る未解決の例を残した。
- [外部版の組み立て方](../../../../../external/gufo-nemosand/README.md)と[試験手順](../../../../../external/gufo-nemosand/tests/README.md)からCPU試験と実機照合を再開できる。
- [NemoSandのライセンス](../../../../../external/gufo-nemosand/LICENSE.NemoSand)と各資産の配布条件は別々に確認する。重み、語彙、利用者の会話、応答全文、バイナリはこのブランチに含めない。

### v0.44での更新方針

通常のGufo更新はToR-O3/gufoの最新の `main` から始める。この保存ブランチは `codex/nemosand-v0440-main`。更新用ブランチに[台帳](../../../../customizations.md)の「凍結中の外部拡張の点検」がなければ、台帳だけのコミット `79c434b9c5f30c334c5787201dd7f500c8f07021` を反映する。更新のたびに標準NemoChonk、拡張SDK、サンプラーとMTP、キャッシュ、本家のEngram対応を点検し、版別記録に差分と影響を残す。保存ブランチの移植、ビルド、大容量資産の取得、再試験は再開時に行う。

### v0.44の再現の基準

| 対象 | 固定した版 |
|---|---|
| Gufo | マージ後の [v0.44](https://github.com/ToR-O3/gufo/commit/7f0edcfe9440da9c406179520fe46da5b72306fc)。実機検証もこの版を使用 |
| モデル | `src/models/nemochonk_nano` のGitツリー `72db83cab2dfee47cf994af8dca6a5ae551c7599`。初期開発時の `02c3c7e9` と同一 |
| 外部版 | `214f5270d4869c8c59451a6e23f430d40260533f`。標準外部版0.1.0と改修外部版0.1.1を同じツリーから生成 |
| 依存資産 | [当時の固定版とSHA-256](https://github.com/ToR-O3/gufo/blob/5d81a2e24c2c1ed1b6e5d72088fc4772c6b18d93/external/gufo-nemosand/upstream.lock)、[実際に照合した4ファイルとモジュールの識別値](evidence/build.json) |

凍結時に独立したクローンで組み立て直し、実機試験に使った標準外部版72ファイル・改修外部版89ファイルと各ファイルの内容が一致した。両設定例の構文、CPU、旧版ゲート比較、サンプラー試験を再確認した。実機の数値は2026-12-25の記録を用いた。

### 凍結時に決めた再開手順

1. **保管先を確認する。** 本体を再利用できる場合、追加するQ8_0表は208,902,215,392 B、語彙は5,782,365 B、M4-Sparseは圧縮時139,643,490 B。合計約209.05 GBに展開、ビルド、キャッシュ分を加える。WSL内の空きと仮想ディスクの保存先の両方を確認する。表は必要な行だけ読むが、ファイル全体の保管先が要る。
2. **差分を分離する。** 保存版を残し、再開時の `main` から別の作業ブランチを作る。点検記録と照らして本家で代替できる処理を除き、外部版の差分を移植する。固定コミットとモデルツリーを更新し、パッチの適用位置を再確認する。生成済みの `build/module` は直接編集しない。
3. **基準を取り直す。** CPU試験の後、対象版のホストとSDKをそろえて再ビルドする。通常環境と別のストア、キャッシュ、ポートを使う。標準内蔵版、標準外部版、改修版の全OFFを同条件で照合する。思考の再突入とMTPの既知例を再現し、アップデートで変わった挙動を分ける。
4. **実資産との一致を先に調べる。** [資産準備](../../../../../external/gufo-nemosand/README.md)に従い語彙、表、アダプタ、設定の照合記録を確認する。固定温度で作者の実装と同じ中間入力を用意し、再分割ID、24行、マスク、Q8展開、射影、ゲート、残差、正規化を順に比較する。発火ゼロを合格に含めない。
5. **残る4条件を検証する。** [6条件の試験票](../../../../../external/gufo-nemosand/tests/acceptance.csv)をコピーし、固定1.00と思考0.93→回答0.60の各々で全区間共通、区間別を試す。分割、未見入力、再思考、MTP、混在、復元後の128トークン、注入条件間のキャッシュ分離、キャンセル、画像とツールを確認する。早期終了は終了IDと長さを照合する。
6. **採用を判断する。** 機能確認の後で品質、思考長、上限到達、待ち時間、SSD読み出し、メモリを比較する。終了後は標準版のストアに戻し、登録、出力、既存のQwen提供者を再確認する。通常設定への採用は実測後に判断する。

#### K2・Vだけを計算する版との比較

`external/gufo-nemosand` で `python3 tools/assemble.py` を実行後、次の手順で試験専用の全幅版を復元できる。保存した[比較用の差分](../../../../../external/gufo-nemosand/tests/reference/full-width.patch)は通常の組み立てには適用されない。空の作業先で実行する。

```sh
(
  set -eu
  mkdir build/full-width
  cp -R build/module/. build/full-width/
  cp tests/reference/projection_math.hpp build/full-width/nemosand/
  patch -d build/full-width --batch --fuzz=0 -p1 < tests/reference/full-width.patch
  PYTHONPATH=tools python3 -c 'from assemble import digest; from pathlib import Path; print(digest(Path("build/full-width")))'
)
```

凍結版で復元した全幅版は89ファイル、識別値は `5aa1161a7dfbe2cfe6342a3aaa6ba85fd803b33bab0e84dda192640725991f2a`。保存していた比較用ソースとファイル単位で一致した。K2・V版との差分は `projection.cpp` と `projection_math.hpp` のみ。同一条件でK2、V、ゲート、残差、正規化後の値、logits、確定IDのビット一致を確認する。実機での比較は保留中。

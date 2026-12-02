# カスタム台帳

このforkのv0.38.1、製品コードd5bf8eb2に実装したカスタムをまとめています。モデル名ではなく重み形式と処理の役割を基準にしています。

## 実装内容

|対象|方針|実装と検証|
|---|---|---|
|Q/IQ/Q2_0、Q5_0 expert|継続|追加形式を共通演算へ接続。独立量子化fixture、routed/paired演算を確認|
|HCの層別形式判定|継続|実際の消費先ごとに判定。混在HCの数値検査|
|HC/GDN F16入力再利用|調整|公式mix_next融合と共存。外部StagesへFP32入力を具体化し、alias guardとstage-seamを確認|
|BF16 HC/PLE固定順序|継続|公式BF16処理をHC/PLEへ適用。幅・境界で丸めを保持|
|浮動小数点重み|継続|形式・構造でアップロード。GGUFとhost shardを確認|
|外部PLE|調整|公式WeightSourceの所有権へ接続。metadata、寿命、cache identity、外部Q8実入力を確認|
|外部拡張API|調整|公式SURFACEへ追従し、追加形式・PLEの変更記録を保持。0.3.59、212パスを確認|
|Q6_K出力MTP軽量化|調整|Q6_K→Q4_Kの厳密検査を保持。公式sketch選別へ接続し、独立丸めとbatch幅の一致を確認|
|DFlash2共通backend・同時生成|継続|公式未対応のFlash-Next接続を保持。実提案・採用、2セッションとAR対照を確認|
|DFlash2継続状態|調整|遅延GDN状態を保存・複製前に具体化。使用済みslotへ復元し新規実行とlogits・出力・RNGを比較|
|WSL eager|継続|既採用のWSL条件とAMD_SERIALIZE_COPY=2を保持|
|共有expert並行化・校正|調整|公式prefetch・MoE epilogue融合へ混在形式の経路を接続|
|raw prompt整列checkpoint|継続|split-only adapterの現在状態に対するCaptureBytesを保持|
|実メモリ圧力と断片化の区別|継続|host floor条件を保持。貸し出し回帰と実モデルで再利用を確認|
|日本語ASR|継続|単一safetensorsとtied出力のロード。対象CPU fixtureを確認|
|Windows CI取得補修|継続|ccache/vcpkg取得補修を保持。Windows実行は未検証|

## 検証範囲

主な実モデル検証はFlash-NextのUnsloth v3.1 IQ4_XS系です。対応コードがあることと、他の配布モデル・構造で実機検証したことは区別してください。Windows native、NPU、画像の実機合格をこの台帳から推定しないでください。

CPU契約、対象GPU演算、実モデルの同時生成と継続、AR・内蔵PLE MTP・外部Q8 PLE MTP・DFlash2のHTTPを検証しています。検査数、測定結果、未確認範囲は[採否と検証記録](internal/reviews/v0381/README.ja.md)を参照してください。

起動時だけの短縮より、通常の推論速度を優先します。公式で満たせる処理は公式へ寄せ、独自の再実装や不要なコピー・変換を増やしません。形式・処理に即した命名と既存コードの再利用を基本にします。

## 詳細と履歴

- [今回の採否・公式への統合・不採用試作・検証記録](internal/reviews/v0381/README.ja.md)
- [バージョン別レポート](reports/README.md)
- [共通ベンチ方針](benchmark-policy.md)

過去の棚卸しは各版の記録を参照してください。この台帳へ過去の未採用案や当時の起動設定を混在させないようにします。

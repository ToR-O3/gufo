# Gufo v0.39.0 作業記録

回避パッチ適用前の記録です。適用後の定例ベンチは[版別レビュー](../../../README.ja.md)に収録しました。

作業ブランチは `codex/v0390-custom-integration`。上流タグ ca42c176 を統合し、WSL用候補イメージを製品コード 1c84f7da からビルドした。27Bのテスト専用リンク修正は aaf2978d。最新版の採否と集計は[版別レビュー](../../../README.ja.md)を参照。

|項目|証拠|
|---|---|
|ビルド・Docker|製品ビルド（ローカル記録 `release-build-r2-result.json`）、パッケージ（ローカル記録 `package-result.json`）、実行ファイルSHA-256（ローカル記録 `engine.sha256`）、候補イメージ（ローカル記録 `image-name.txt`）|
|移植と回帰テスト|初回競合（ローカル記録 `original-conflicts.json`）、ファイル移設の照合（ローカル記録 `path-port.json`）、CPU 4件（ローカル記録 `focused-compile-test.log`）、構文の再検査（ローカル記録 `syntax-recheck.json`）、テストリンク再実行（ローカル記録 `regression-build-r2-result.json`）|
|8並列 HTTP|公式判定（ローカル記録 `c8-http/builtin/completed.json`）、単独対照との照合（ローカル記録 `c8-http/verified.json`）、HTTP応答差分（ローカル記録 `c8-http/failed-wire-comparison.json`）|
|8スロットのネイティブ診断|復元と生成のログ（ローカル記録 `c8-native/driver.log`）、診断用ソース（ローカル記録 `c8-native/continuation-c8-restore-check.cpp`）、再現入力（ローカル記録 `c8-native/input.txt`）|
|4構成のHTTP実測|AR（ローカル記録 `mode-smoke/ar.json`）、内蔵PLE MTP（ローカル記録 `mode-smoke/builtin.json`）、外部Q8 PLE MTP（ローカル記録 `mode-smoke/external-q8.json`）、DFlash2（ローカル記録 `mode-smoke/dflash2.json`）|
|通常v0.36.0への復帰|8並列後（ローカル記録 `c8-http/builtin-window.json`）、ネイティブ診断後（ローカル記録 `c8-native/native-window.json`）、4構成後（ローカル記録 `mode-smoke/mode-window.json`）|

採用を止めているのはキャッシュから復元した複数スロットのAR生成である。実機でGDNの次トークン用状態の破損を確認した。[単体試験・実モデルでの原因検証](cause-study/README.ja.md)に記録した。正式定例は未実施。

[v0.36とv0.39の状態破損の比較、回避案の実機検証](v036-comparison/README.ja.md)

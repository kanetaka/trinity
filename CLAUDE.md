# trinity

リアルタイムレンダリングのための高速3Dレンダリングエンジン（C++ / Vulkan / ImGui / CMake）。

## 常に従うルール
- [.claude/rules/project.md](.claude/rules/project.md) のコード規約・命名規則・禁止事項に必ず従うこと
- オープンソースのため、コミット前に必ず `privacy-check` スキルでチェックし、問題が残っている場合はコミットしないこと

## 仕様書
- `doc/spec`: 現在の仕様。現在の実装のみを簡潔に書く
- `doc/history`: 仕様の変更履歴と経緯
- 仕様が変わる変更をしたら、同じコミットで両方を更新する

## スキル
- `architecture`: ファイルの作成・移動・削除、クラス・構造体・関数・モジュールの定義時に必ず参照する
- `graphics`: 座標・行列・クォータニオン・カメラ・シェーダー等、計算を伴う処理の実装時に参照する
- `trinity-review`: コードレビュー時に参照する
- `privacy-check`: コミット前に必ず実行し、絶対パス・個人情報・機密情報が含まれていないか確認する
- `commit-message`: コミットメッセージの作成・提案時、およびコミット実行前に参照する

## ビルド
- 依存ライブラリはvcpkgで管理（`vcpkg.json`）
- 構成: `cmake --preset default`（出力先は `build/`）
- ビルド: `cmake --build build --config Debug`
- シェーダーはSlang（`asset/shader/**/*.slang`）で、`slangc` によりビルド時にSPIR-Vへコンパイルされる

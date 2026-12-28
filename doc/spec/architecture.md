# アーキテクチャ仕様

現在の実装を記述する。変更の経緯は[history/architecture.md](../history/architecture.md)を参照。

## 設計方針
- オブジェクト指向 + コンポーネント指向
- 振る舞いは、`Object` の継承ではなくコンポーネントの付与で実装する

## シーン
- `Scene` は `Object` の階層を所有する
- `Object` は名前、親子関係、トランスフォーム、コンポーネントを持つ
- トランスフォームは位置（`dvec3`）、回転（`quat`）、一様スケール（`float`）で構成する

| 型 | 役割 |
| --- | --- |
| `IComponent` | 全コンポーネントの基底。描画順とGPUリソースの設定を扱う |
| `IRenderable` | 描画コマンドを記録する |
| `IPreRenderable` | 描画前に、カメラに依存する準備（ソートなど）を行う |
| `PointCloudComponent` | 点群の読み込みまたは実行時の差し替え、ソート、描画 |
| `SplatComponent` | 3D Gaussian Splattingの読み込み、ソート、描画 |

## モジュール

各モジュールは静的ライブラリ（`tri_<モジュール名>`）としてビルドする。

| モジュール | 役割 | 依存先 |
| --- | --- | --- |
| core | アセットパス、ログ | なし |
| geometry | カメラ | core |
| graphics | Vulkanのラッパー | core |
| scene | シーングラフ、コンポーネント、ファイル入出力、COLMAPによる再構成、Azure Kinectからの取得 | core, geometry, graphics |
| renderer | 描画、UI | core, geometry, graphics, scene |
| app | アプリケーションの初期化とメインループ | 上記すべて |

## Azure Kinect
- `KinectCapture` がワーカースレッドで色付き点群を取得し、最新の1フレームだけを保持する
- `Application` が毎フレーム新しい点群を受け取り、`PointCloudComponent` の点を差し替える。`View` メニューの「Clear Stream When No Data」（既定ON）が有効な場合、ストリーミングの停止やフレーム途絶（1秒以上未到達）時に点群を空にして背景でクリアする
- ストリーミング中は `RgbdVideoRecorder` により、RGB画像（8bit 3ch・H.264非可逆圧縮）、Depth画像（16bit 1ch・FFV1可逆圧縮）、およびフレーム毎のカメラパラメータ（JSON、`S_TEXT/UTF8` 字幕トラック）をMatroska（`.mkv`）動画ファイルへ録画できる。録画時はRGBとDepthの位置合わせ有無（Aligned / Raw）と、レンズ歪み補正有無（Distorted / Undistorted）を切り替えられ、未位置合わせ時はColorカメラ内部パラメータとDepth→Color外部パラメータも保存する
- 録画した `.mkv` ファイルは `RgbdVideoPlayer` で読み込み、フレーム毎のメタデータから位置合わせ・歪み補正の有無を自動判別して色付き点群へ復元し、再生・一時停止・コマ送り・シーク・ループ再生できる
- Azure Kinect Sensor SDKは任意の依存で、構成時に見つからなければKinect機能を除いてビルドする。CMakeオプション `TRI_ENABLE_KINECT` で無効にできる

## ディレクトリ構成

| パス | 内容 |
| --- | --- |
| `asset/model` | 3Dモデル |
| `asset/shader` | シェーダー（Slang） |
| `asset/texture` | テクスチャ |
| `build` | ビルド成果物（コミットしない） |
| `doc/spec` | 現在の仕様 |
| `doc/history` | 仕様の変更履歴と経緯 |
| `src/app` | app |
| `src/core` | core |
| `src/geometry` | geometry |
| `src/graphics` | graphics |
| `src/graphics/pipeline` | パイプライン |
| `src/graphics/resource` | バッファー、画像、サンプラー |
| `src/graphics/surface` | サーフェス |
| `src/scene` | scene |
| `src/scene/component` | コンポーネント |
| `src/scene/io` | ファイル入出力、COLMAP、Azure Kinect |
| `src/renderer` | renderer |
| `src/renderer/ui` | UI |
| `tools` | 補助ツール |

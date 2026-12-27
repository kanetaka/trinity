# trinity

リアルタイムレンダリングのための高速3Dレンダリングエンジンです。C++とVulkanで実装しています。

- 点群（PLY）と3D Gaussian Splatting（PLY）の表示
- [COLMAP](https://colmap.github.io/)による、画像からの点群の再構成
- Azure Kinectの色付き点群のリアルタイム表示

## 動作環境

現在、ビルドと起動を確認しているのはWindows（x64）のみです。LinuxとmacOSへの対応を目指していますが、ビルド設定の一部とファイル選択ダイアログがWindows専用のため、まだそのままでは利用できません。

実行にはVulkan 1.3に対応したGPUとドライバーが必要です。

## 開発環境の構築

### 1. 必要なツールをインストールする

| ツール | 補足 |
| --- | --- |
| [Git](https://git-scm.com/) | |
| [Visual Studio](https://visualstudio.microsoft.com/) | 「C++によるデスクトップ開発」ワークロードを選択する |
| [CMake](https://cmake.org/) 3.26以上 | Visual Studio 2026を使う場合は4.2以上 |
| [Vulkan SDK](https://vulkan.lunarg.com/) | シェーダーコンパイラー `slangc` を含むバージョン（1.3.296以上） |
| [vcpkg](https://github.com/microsoft/vcpkg) | 次の手順でインストールする |
| [Azure Kinect Sensor SDK](https://github.com/microsoft/Azure-Kinect-Sensor-SDK) 1.4 | 任意。Azure Kinectを使う場合のみ必要 |

### 2. vcpkgを準備する

任意のフォルダーで実行します。

```powershell
git clone https://github.com/microsoft/vcpkg.git
cd vcpkg
.\bootstrap-vcpkg.bat
setx VCPKG_ROOT "$PWD"
```

環境変数を反映するため、ここでターミナルを開き直してください。

SDL3、ImGui、COLMAPなどの依存ライブラリは、[vcpkg.json](vcpkg.json)に基づいて次の構成時に自動でインストールされます。

### 3. ソースコードを取得してビルドする

```powershell
git clone https://github.com/kanetaka/trinity.git
cd trinity
cmake --preset default
cmake --build build --config Debug
```

初回の構成では依存ライブラリをソースからビルドするため、時間がかかります。2回目以降は短時間で終わります。

Releaseビルドの場合は、`--config Release` を指定します。シェーダー（`asset/shader/**/*.slang`）は、ビルド時にSPIR-Vへコンパイルされます。

## 実行方法

```powershell
.\build\bin\Debug\trinity.exe
```

Releaseビルドの場合は `.\build\bin\Release\trinity.exe` です。

### モデルを表示する

メニューの `File` > `Import` から、種類に合った項目を選びます。

| メニュー | 対象 | サンプル |
| --- | --- | --- |
| `Import Point Cloud(*.ply)` | 点群 | `asset/model/point-cloud/sample.ply` |
| `Import 3DGS(*.ply)` | 3D Gaussian Splatting | `asset/model/gs/sample.ply` |

### カメラを操作する

| 操作 | 動作 |
| --- | --- |
| マウス左ボタンのドラッグ | 回転 |
| マウス中ボタンのドラッグ | 平行移動 |
| マウスホイール | ズーム |
| `W` / `S` | 前進 / 後退 |
| `A` / `D` | 左 / 右へ移動 |
| `E` / `Q` | 上 / 下へ移動 |

### コマンドラインオプション

| オプション | 説明 |
| --- | --- |
| `-h`, `--help` | ヘルプを表示する |
| `-t`, `--title <文字列>` | ウィンドウのタイトルを指定する |
| `--reconstruct <フォルダー>` | ウィンドウを開かずにCOLMAPで再構成し、終了する（品質はLow固定） |
| `--kinect` | 起動と同時にAzure Kinectの取得を開始する |

## Azure Kinectの点群を表示する

1. Azure KinectをUSBと電源に接続する
2. メニューの `Device` > `Azure Kinect` > `Start Streaming` を選ぶ
3. 終了するときは `Stop Streaming` を選ぶ（最後のフレームは表示されたまま残る）

深度の解像度と視野角は、停止中に `Depth Mode` で変更できます。`Detailed` のモードは点数が多いため、Releaseビルドでの使用をおすすめします。

SDKは構成時に自動で検出されます。SDKを後からインストールした場合は、`cmake --fresh --preset default` で構成し直してからビルドしてください。

## 画像から点群を再構成する

1. 対象物を複数の視点から撮影した画像を、1つのフォルダーに入れる
2. メニューの `File` > `Reconstruct Dense Point Cloud (COLMAP)...` でフォルダーを選ぶ
3. `Quality` を選び、`Start Reconstruction` を押す

選んだフォルダーに `images` フォルダーがある場合は、その中の画像を使います。結果は、選んだフォルダー内の `colmap_workspace` に保存されます。密な点群がすでにある場合は再計算せずに読み込むため、やり直すときは `colmap_workspace` を削除してください。

### 密な点群を生成するには

vcpkgで導入されるCOLMAPはCUDAに対応していないため、密な点群の生成には、NVIDIA製GPUと[CUDA版のCOLMAP](https://github.com/colmap/colmap/releases)が別途必要です。インストール後、環境変数 `COLMAP_EXE` に `COLMAP.bat` のパスを設定し、ターミナルを開き直してください。

```powershell
setx COLMAP_EXE "<COLMAPのフォルダー>\COLMAP.bat"
```

## トラブルシューティング

| 症状 | 対処 |
| --- | --- |
| 構成時に依存ライブラリが見つからない | `VCPKG_ROOT` がvcpkgのフォルダーを指しているか確認し、`cmake --fresh --preset default` を実行する |
| Visual Studioの更新後に `is not a full path to an existing compiler tool` と表示される | `cmake --fresh --preset default` で構成し直す |
| 起動時に `failed to open shader file` と表示される | `slangc` が見つからず、シェーダーがコンパイルされていない可能性がある。Vulkan SDKを確認し、`cmake --fresh --preset default` で構成し直してからビルドする |
| メニューに `Azure Kinect (not included in this build)` と表示される | Azure Kinect Sensor SDKをインストールし、`cmake --fresh --preset default` で構成し直してからビルドする |
| Azure Kinectの取得を開始できない | USBと電源の接続を確認し、Azure Kinect Viewerなど、センサーを使用中の他のアプリを終了する |
| Debugビルドの起動時に `failed to create instance` と表示される | Debugビルドは検証レイヤーを使うため、Vulkan SDKが正しくインストールされているか確認する |

## ライセンス

[Apache License 2.0](LICENSE.txt)

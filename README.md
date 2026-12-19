# DirectX 12 で学ぶ頂点シェーダー

回転する立方体を使って、頂点シェーダーが **位置をクリップ空間に変換し、色とテクスチャ座標（UV）をピクセルシェーダーに渡す** 流れを確認できる C++ / HLSL サンプルです。

| `1` 頂点色 × テクスチャ | `2` 頂点色 | `3` UV |
| :---: | :---: | :---: |
| ![市松模様と頂点色を合成した立方体](docs/combined.png) | ![頂点色を補間した立方体](docs/color.png) | ![U を赤、V を緑で示した立方体](docs/uv.png) |

起動したら **Space** で回転を止め、**1 → 2 → 3** の順に切り替えてみてください。形と向きはそのままで、市松模様が消え、次に各面の UV が見えます。UV 表示では各面の左上が黒、右上が赤、左下が緑、右下が黄色です。

## Visual Studio 2026 でビルドする

1. Windows 10 / 11（x64）で Visual Studio Installer を開き、**C++ によるデスクトップ開発**、MSVC v145（x64/x86）、Windows SDK をインストールします。動作確認には Windows SDK 10.0.26100.0 を使用しました。
2. [VertexShader.sln](VertexShader.sln) を Visual Studio 2026 で開き、プラットフォームを **x64**、構成を **Debug** または **Release** に設定します。
3. **Ctrl + Shift + B** でビルドし、**F5** でデバッグ実行、または **Ctrl + F5** で通常実行します。

コマンドラインからは、Visual Studio 2026 の Developer PowerShell でリポジトリのルートに移動し、次のコマンドを実行します。

```powershell
msbuild .\VertexShader.sln /m /p:Configuration=Release /p:Platform=x64
.\x64\Release\VertexShader.exe
```

Debug 版の出力先は `x64\Debug\VertexShader.exe` です。ビルド時に `FxCompile` が HLSL（Shader Model 5.1）をコンパイルし、生成したバイトコードを実行ファイルに組み込みます。テクスチャも起動時に生成するため、外部の画像や追加の NuGet パッケージは不要です。

## キー操作

| キー | 動作 |
| --- | --- |
| `1` / `2` / `3` | 頂点色とテクスチャの合成 / 頂点色のみ / UV の可視化 |
| `Space` | 自動回転を停止・再開 |
| `←` `→` / `↑` `↓` | 自動回転を止めて左右・上下に回転 |
| `R` | 角度と表示モードを初期状態に戻し、自動回転を再開 |
| `Esc` | 終了 |

## 頂点データを追う

### 1. モデル空間の位置と属性を用意する

[Cube.h](src/Cube.h) の `Vertex` は位置、色、UV を持ちます。立方体の角は8か所ですが、同じ角でも面ごとに色と UV を指定できるように、6面 × 4頂点の計24頂点を用意しています。36個のインデックスで12枚の三角形を描きます。

| C++ のメンバー | HLSL の入力 | 頂点シェーダーの出力 |
| --- | --- | --- |
| `position` | `float3 : POSITION` | `float4 : SV_POSITION`（クリップ空間の位置） |
| `color` | `float3 : COLOR0` | `float3 : COLOR0`（RGB） |
| `uv` | `float2 : TEXCOORD0` | `float2 : TEXCOORD0`（各面で 0〜1） |

### 2. 頂点シェーダーで座標を変換する

[Renderer.cpp](src/Renderer.cpp) の `Renderer::render` で、モデルの回転、カメラ、透視投影を表す行列を `world * view * projection` の順に合成し、ルート定数として `b0` に渡します。[VertexShader.hlsl](shaders/VertexShader.hlsl) の中心は次の3行です。

```hlsl
output.position = mul(float4(input.position, 1.0), worldViewProjection);
output.color = input.color;
output.uv = input.uv;
```

位置には同次座標の `w = 1` を加えます。DirectXMath の行ベクトルに合わせて HLSL で行列を `row_major` と宣言し、転置せずに渡します。出力の `w` はそのまま残し、後段で透視除算が行われます。

### 3. 補間した色と UV から画素の色を決める

[頂点シェーダーの出力とピクセルシェーダーの入力](shaders/Varyings.hlsli) は共通の構造体です。ラスタライザーが三角形の内部で色と UV を透視補正付きで補間します。[PixelShader.hlsl](shaders/PixelShader.hlsl) は表示モードに応じて、次のいずれかを出力します。

- **合成**では、UV を使って 8 × 8 マスの市松模様から明るさを読み、補間した頂点色に掛けます。
- **頂点色**では、補間した RGB をそのまま表示します。
- **UV** では、`(R, G, B) = (U, V, 0)` として座標を可視化します。

## 動作確認

既定のデバイスで Direct3D 12 を初期化できない場合は、CPU で描画する WARP に切り替わります。明示的に WARP を使う場合は `--warp` を指定します。

```powershell
.\x64\Debug\VertexShader.exe --warp
```

`--capture` を指定すると、ウィンドウを表示せずに初期角度で3モードを描画し、作業ディレクトリの `combined.bmp`、`color.bmp`、`uv.bmp` に上書き保存して終了します。

ビルド後に [VerifyCapture.ps1](tests/VerifyCapture.ps1) を実行すると、画像サイズ、各面の色、市松模様の明暗、UV の向きを代表点の画素値から検証できます。検証画像とログは `obj\captures\` 以下に保存されます。

```powershell
.\tests\VerifyCapture.ps1 -Configuration Debug -Warp
.\tests\VerifyCapture.ps1 -Configuration Release
```

Debug 版では利用可能な場合に Direct3D 12 デバッグレイヤーを有効にします。同期処理を追いやすくするため、毎フレーム `Present` 後にフェンスで GPU の完了を待ってから、コマンドアロケーターを再利用します。

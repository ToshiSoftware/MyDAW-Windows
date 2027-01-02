# MyDAW for Windows

**Version 6.2** · [English README](README.md)

Mac 版 [MyDAW](https://github.com/ToshiSoftware/MyDAW)（v6.2）の Windows 版です。機能は Mac 版と同じです。

- 技術: C++20 + [JUCE](https://juce.com/) 8、CMake、Visual Studio（MSVC x64）
- オーディオ: ASIO® と WASAPI
- プラグイン: VST3
- プロジェクトファイル（`.mydaw` と `Recordings/`）は Mac 版と共通

<img src="ThirdParty/ASIOSDK/Steinberg%20ASIO%20Logo%20Artwork/ASIO-compatible-logo-Steinberg-TM-BW.png" alt="ASIO Compatible" height="80">

ASIO is a registered trademark of Steinberg Media Technologies GmbH.

移植の計画と、Mac 版のソースとの対応は [docs/PORTING_PLAN_jp.md](docs/PORTING_PLAN_jp.md) を参照してください。

## ダウンロード

[Releases](../../releases) ページにインストーラー（`MyDAW-<バージョン>-Setup.exe`）と完全なソース（`MyDAW-<バージョン>-source.zip`）があります。

インストーラーにはコード署名がないため、実行時に Windows SmartScreen の警告が出ることがあります。「詳細情報」→「実行」で進めてください。動作環境は 64 ビットの Windows 10／11 です。

### 操作マニュアル

Windows 版の操作マニュアルは [docs/manual](docs/manual) にあります（[日本語 PDF](docs/manual/OperationManual_jp.pdf)、[英語 PDF](docs/manual/OperationManual_en.pdf)）。インストーラーでも一緒にインストールされ、MyDAW の「ヘルプ」→「MyDAW ヘルプ」（F1）で開きます。

### サンプルのプロジェクト

サンプル曲のプロジェクトは、Mac 版の Releases ページ https://github.com/ToshiSoftware/MyDAW/releases から入手できます（`MyDAW.zip` 以外の `.zip`）。プロジェクトの形式は共通なので、Windows 版でもそのまま開けます。好きな場所に展開し、中の `.mydaw` を「ファイル」→「プロジェクトを開く…」で開いてください（ダブルクリックでも開けます）。`Recordings` フォルダーは `.mydaw` と同じ場所に置いたままにしてください。

---

## 開発環境の準備

| 必要なもの | 状態の確認 | 入手方法 |
| --- | --- | --- |
| Visual Studio 2019／2022 の「C++ によるデスクトップ開発」 | VS Installer | 導入済み（VS 2019 Professional、MSVC 14.29） |
| **Windows 10／11 SDK** | `C:\Program Files (x86)\Windows Kits\10\Include` があるか | 導入済み（10.0.22000）。VS Installer → 変更 → 個別のコンポーネント →「Windows 11 SDK」 |
| **CMake 3.22 以上** | `cmake --version` | 導入済み（4.4.4）。`winget install Kitware.CMake`（VS 2019 付属の CMake 3.20 は古くて使えません） |
| Git（推奨） | `git --version` | 導入済み（2.56.1）。`winget install Git.Git` |

JUCE は最初のビルドのときに CMake が GitHub から自動でダウンロードします（インターネット接続が必要）。
手元の JUCE を使いたい場合は `ThirdParty/JUCE` に置くと、そちらが優先されます。

### ASIO SDK

配布版は ASIO を有効にします。ASIO SDK（2.3.5）は GPLv3 で使い、使うファイルだけをリポジトリに含めています（`ThirdParty/ASIOSDK`。含めるファイルは `.gitignore` で指定）。

- `ThirdParty/ASIOSDK` があれば、ビルドで自動的に ASIO が有効になります。ASIO なしでビルドするときは `-NoAsio` を付けます。
- ASIO の名前とロゴは Steinberg ASIO Usage Guidelines に従います（[移植計画 §4](docs/PORTING_PLAN_jp.md)）。

---

## ビルドと起動

```powershell
./scripts/build.ps1               # Release ビルド
./scripts/build.ps1 -Run          # ビルドして起動
./scripts/build.ps1 -Config Debug -Run
./scripts/build.ps1 -Clean        # ビルドフォルダーを消してからビルド
./scripts/build.ps1 -Test         # ビルド後に .mydaw 互換テスト（tests/）を実行
./scripts/build.ps1 -NoLame       # MP3 エンコーダー（libmp3lame.dll）を置かない
```

ビルドフォルダーは Google ドライブの外（`%LOCALAPPDATA%\MyDAW-Windows\build`）に作ります。Google ドライブ内でビルドすると、同期とファイルのロックで遅く・不安定になるためです。
成果物は `%LOCALAPPDATA%\MyDAW-Windows\build\MyDAW_artefacts\Release\MyDAW.exe` です。C ランタイムは静的にリンクするので、Visual C++ 再頒布可能パッケージは要りません。

MP3 の書き出しに使う `libmp3lame.dll`（LAME 3.100、LGPL）は、`scripts/build-lame.ps1` が公式のソースを取ってきて（SHA-256 を確認）ビルドし、`MyDAW.exe` の隣に `LAME-COPYING.txt` と一緒に置きます。初回だけネットからのダウンロードとビルドが入り、以降は `%LOCALAPPDATA%\MyDAW-Windows\lame` のものを使います。

### 配布物を作る

```powershell
./scripts/make-manual.ps1         # 操作マニュアルの PDF を docs/manual の HTML から作る（Microsoft Edge を使う）
./scripts/make-installer.ps1      # ビルドとテスト → 検査 → インストーラー → 完全なソースの zip
./scripts/make-release.ps1        # 上を実行して、GitHub の Releases に v<バージョン>.<ビルド日時>（例 v4.1.20261218.2110）として公開（gh が必要。マニュアルの PDF も添付）
./scripts/check-public.ps1        # 公開するものに非公開の名前がないか（単独で）
./scripts/check-strings.ps1       # GUI の文字列に日本語訳の抜けがないか（単独で）
```

出力は `%LOCALAPPDATA%\MyDAW-Windows\release` の `MyDAW-<バージョン>.<ビルド日時>-Setup.exe` と `MyDAW-<バージョン>.<ビルド日時>-source.zip` です。インストーラーには [Inno Setup 6](https://jrsoftware.org/isinfo.php) が要ります。`check-public.ps1` の単語リストは非公開なのでリポジトリにはなく、場所を環境変数 `CHECK_PUBLIC_WORDS` などで渡します（スクリプトの説明を参照）。

インストーラーは、すべてのユーザー（Program Files）か現在のユーザーだけかを選んでインストールし、スタートメニューへの登録と `.mydaw` の関連付け（選択可）を行います。アンインストールで関連付けも消えます。ユーザーの設定（`%APPDATA%\MyDAW`）とプロジェクトには触れません。

> PowerShell でスクリプトの実行が拒否される場合は、`powershell -ExecutionPolicy Bypass -File scripts\build.ps1` で実行してください。

アプリでできること:

- 起動画面（新規プロジェクト、プロジェクトを開く、最近使ったプロジェクト）
- `.mydaw` を開く・保存する・名前を付けて保存（Mac 版と相互に読み書きできる形式）
- 自動保存と復元: プロジェクトファイルを一定の間隔（1〜60 分）で `autosave\` フォルダーに保存（再生中と録音中は保存しない。5〜99 個を残す）。正常に終了しなかったときは、次の起動で、最後の自動保存から復元するか、最後の手動保存を開くかを選ぶ
- メニュー（ファイル／編集／ヘルプ）、設定画面（言語、オーディオドライバー、入出力機器、サンプルレート、バッファサイズ、補正、クリック音量、ロールバック）、About（ライセンスとサードパーティの表示）
- 再生と録音（24-bit WAV。遅延補正、パンチイン／アウト、ロールバック、メトロノーム、インプットモニター）。Space で再生／停止、R で録音、← で先頭へ
- アレンジャー（トランスポートバー、ルーラー、トラックヘッダー、波形とフェードの表示、ズーム、トラックの高さ、ソング開始・終了フラグ）
- 編集: クリップの移動（トラック間も）、トリム、ゲイン、フェードとカーブ、分割、複製、削除、ミュート、複数選択（Shift／Ctrl クリック、マーキー、Ctrl+A）、クリップの下半分のドラッグか Ctrl ドラッグの範囲選択（削除／クロップ／分割）、カット／コピー／ペースト、Alt ドラッグで複製、ノーマライズ、逆再生、無音部を除いたクリップの作成（結果を見ながら調整）、右クリックメニュー、UNDO／REDO（Ctrl+Z／Ctrl+Y）
- ARA 対応: クリップを Melodyne（別売り、VST3 版）で開き、音符ごとに音程を補正。編集はプロジェクトに保存し、録音ファイルは書き換えない。設定で OFF にできる
- グループフォルダ: フォルダの G を ON にすると、中のオーディオトラックの R・I、テイク、クリップと範囲の編集、「トラックへコピー」が全トラックに共通（ドラムなどのマルチマイク録音向け。ミキサーは個別）
- トラック: ヘッダーのドラッグで並べ替え、フォルダ（開閉、M／S、格納）、トラック色の変更、トラックの削除（確認あり）、複製、WAV／AIFF のドロップ取り込み
- ミキサー: トラック・FX・マスターのストリップ（INSERT／SEND／コントロール）、フェーダー（+6 dB まで）、パン、M／S、ステレオメーター（ピークホールド）、値のダブルクリック入力、FX チャンネル（追加・名前変更・削除、センド、FX ソロ）、Shift／Ctrl クリックでのまとめて操作、ミキサーの高さ変更とたたむ／開く、ヘッダーメニューの「ミキサーに表示」
- ボリュームオートメーション: トラックとマスターの [A]（+12 dB 〜 -∞、点の追加・移動・削除・値の入力、Alt ドラッグで曲線、「直線に戻す」、複数選択、まとめて移動、Ctrl+C／Ctrl+V で別のトラックへもコピー）
- コードトラック: ルーラーの下のコード名の行（「＋」→「コードトラックを追加」、1 プロジェクトに 1 つ）。ルーラーの拍の番号
- プラグイン（VST3 エフェクト）: 起動時に別プロセスで検出してキャッシュ（`%APPDATA%\MyDAW\vst3-scan-cache.json`）、INSERT／POST の「＋」で挿入、● で ON／OFF（OFF でも遅延をそろえたまま切り替え）、× で削除、ドラッグで並べ替え（別のチャンネルへは設定ごとコピー）、名前のクリックでプラグイン画面（専用画面がなければ汎用画面）、遅延補正、プロジェクトへの状態の保存。この PC で使えないプラグイン（Mac の AU など）は赤字で表示し、理由をツールチップに出します
- 内蔵エフェクト: MyReverb、MyDelay、MyChorusPan、MyChannelStrip、MyDeEsser、MyExpander、MyOverDrive、MyAmbient、MyMaximizer（INSERT／POST の「＋」から挿入。MyMaximizer は CLASSIC／MODERN の 2 モード。Mac 版と同じ専用画面。Mac 版で保存した設定をそのまま読み書き）
- チューナー: トランスポートバーの音叉ボタンで開閉。入力チャンネルを選んで、クロマチック／ギター、ストロボ表示、キャリブレーション（A4 = 430〜450 Hz）
- MIDI: インストゥルメントトラック（VST3 音源）、MIDI 鍵盤での演奏と録音（追加／置き換え）、SMF の読み込みとトラックごとの書き出し、MIDI クリップの編集、サスティンペダルのノートへの反映、ピアノロール（ベロシティ、ピッチベンド、アフタータッチ、各種 CC の欄）、MIDI モニター、ドラムマップ、バスと出力先、音源の複数出力
- 書き出し: マスターの書き出し（WAV 16／24-bit、MP3。サンプルレートの変換）、録音ファイルを最小サイズに最適化、未使用の録音ファイルを Unused フォルダへ移動
- ステータスバーの CPU 表示と音飛び表示
- AI 操作（V5.0）: Claude とのチャット（利用者の Claude Code を使用。Ctrl+Shift+C、オーバーレイ／右に固定／別ウインドウ、会話の履歴）と、外部操作（設定で ON。このユーザーの名前付きパイプ `\\.\pipe\MyDAW-control` に JSON-RPC。Claude Code からは同梱の `mydaw-mcp.exe` を MCP サーバーとして登録）。コマンドは Mac 版の `docs/AI_CONTROL_PLAN_jp.md` と同じ
- コマンドラインやエクスプローラーから `.mydaw` を開く。インストーラーを使わない開発中の関連付けは `scripts/register-file-association.ps1` で登録できます（このユーザーのみ。`-Remove` で削除）

Mac 版の日本語訳を更新したときは `scripts/sync-mac-strings.ps1` でコピーします（Windows 版だけの訳は `Resources/ja.lproj/Windows.strings`）。

---

## ディレクトリ構成

```
MyDAW-Windows/
├── CMakeLists.txt     ビルド設定（JUCE の取得、WASAPI／ASIO、VST3 ホスト）
├── Source/
│   ├── Main.cpp, MainWindow.*   アプリと主ウィンドウ
│   ├── Platform/      Windows 固有の処理
│   ├── Models/        プロジェクトのデータ（Mac 版 Sources/Models に対応）
│   ├── Audio/         オーディオエンジン、デバイス、プラグイン（Sources/Audio）
│   ├── Views/         画面（Sources/Views）
│   ├── Control/       外部操作のサーバーとコマンド（Sources/Control）
│   ├── Chat/          Claude チャット（Sources/Chat）
│   └── BuiltIn/       内蔵エフェクト（Sources/BuiltIn/MyPlugIn）
├── Tools/mydaw-mcp/   MCP 中継（mydaw-mcp.exe。MyDAW.exe の横に置く）
├── Resources/         翻訳、アイコンなど
├── scripts/           ビルド、LAME のビルド、配布物の作成と検査、訳の同期、関連付け
├── installer/         インストーラーの定義（Inno Setup）
├── tests/             .mydaw 互換テストとテスト用ファイル
├── docs/              移植計画、操作マニュアル（manual/：HTML と PDF、画面の画像）
├── licenses/          同梱するライセンス文（GPL-3.0.txt：ASIO SDK 用）
├── ThirdParty/        ASIOSDK、signalsmith、ara（リポジトリに含める）、JUCE（任意。なければ CMake が取得）
├── LICENSE            AGPLv3
└── THIRD_PARTY_NOTICES.md
```

Mac 版の仕様書・解析書は [Mac 版のリポジトリ](https://github.com/ToshiSoftware/MyDAW)（`docs/`）を参照します（コピーはしません）。操作マニュアルは、Mac 版の `docs/manual` の HTML をもとに Windows 版に書き直し、画面を Windows で撮り直したものを `docs/manual` に置いています（模式図の SVG は Mac 版と同じもの）。Mac 版のマニュアルを直したときは、同じ変更をこちらにも入れて `scripts/make-manual.ps1` で PDF を作り直します。

---

## ライセンス

MyDAW for Windows は **GNU Affero General Public License v3**（AGPLv3）で公開しています（[LICENSE](LICENSE)）。Copyright (C) 2026 ToshiSoftware。
JUCE を AGPLv3 で使っているため、MIT ライセンスの Mac 版とはライセンスが異なります。

サードパーティのコンポーネント（JUCE：AGPLv3、VST3 SDK：MIT、ASIO SDK：GPLv3、LAME：LGPL）は [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) にまとめています。各リリースには、JUCE、ASIO SDK、LAME のソースを含む完全なソース（`MyDAW-<バージョン>-source.zip`）を添付します。公開時の決まりは [移植計画 §4](docs/PORTING_PLAN_jp.md) を参照してください。

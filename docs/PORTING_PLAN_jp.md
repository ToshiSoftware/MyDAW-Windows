# MyDAW Windows 版 移植計画

Mac 版 MyDAW v4.0（`../MyDAW`）の機能をそのまま Windows で動かすための計画です。

## 1. 基本方針

| 項目 | 方針 |
| --- | --- |
| 機能 | Mac 版 v4.0 と同等。**仕様の正は Mac 版**（`../MyDAW/README_jp.md`、`docs/SOURCE_SPECIFICATION_jp.md`、`docs/PROJECT_ANALYSIS_jp.md`、操作マニュアル） |
| 言語・基盤 | C++20 + JUCE 8（CMake でビルド、MSVC x64） |
| オーディオ I/O | WASAPI（標準）と ASIO（任意。Steinberg ASIO SDK が必要） |
| プラグイン | VST3（エフェクトと**インストゥルメント**）。Audio Unit は Windows に存在しないため対象外 |
| プロジェクトファイル | `.mydaw`（JSON、version 8。途中のテンポ・拍子の変更や伸縮したクリップがある曲は 9、ピッチを変えたクリップがある曲は 10、ARA の編集がある曲は 11）と `Recordings/` を **Mac 版と共通**にする。どちらの OS でも同じプロジェクトを開けること |
| 画面 | 同じ配置・同じ操作。修飾キーは ⌘ → Ctrl、⌥ → Alt、⇧ → Shift に置き換える |
| 表示言語 | 日本語・英語。翻訳は Mac 版の `Localizable.strings` から変換して共通化する |

### Mac 版との意図的な違い（Windows の制約によるもの）

- **AU → VST3**: AU のエフェクト・インストゥルメントは使えない。Mac の「インストゥルメントは AU のみ」という制約は、Windows では「VST3 インストゥルメント」に置き換わる。
- **既定デバイスの切り替え**: Mac 版は起動中に macOS の既定入出力を切り替えるが、Windows では ASIO／WASAPI でアプリがデバイスを直接開くので、OS の既定は変えない。
- **プロジェクト内のプラグイン状態**: AU の状態（`format: "binary-plist"`）は Windows では読めない。そのプラグインは「この PC では使用できない」として赤く表示する（Mac 版の既存の仕組みと同じ扱い）。VST3 と内蔵エフェクトの状態は両 OS で共通にする（下記 §5）。
- **文字の大きさと太さ**: 文字は Windows 標準の Yu Gothic UI、数値・時刻の等幅は Consolas（Mac 版の SF Mono に近いもの）。JUCE のフォントの高さは SwiftUI のポイントより字が小さく出るので、Mac 版の指定サイズに `Theme::textScale`（1.15）を掛ける。Yu Gothic UI の Regular は細く白が薄く見えるので、太字でない文字は Semibold で描く（Mac 版の SF の medium／semibold に相当）。どちらも `Source/Views/Theme.h` の `font()`／`monoFont()` で一括して決める。
- **macOS 固有の処理は不要**: 拡張属性の除去、コード署名・公証、`ObjCExceptionCatcher`、1 回目のクリックを通す処理など。

## 2. フェーズ

| # | フェーズ | 内容 | 完了条件 |
| --- | --- | --- | --- |
| 0 | 環境構築 ✅ | フォルダー、CMake、JUCE、骨格アプリ | `scripts/build.ps1 -Run` で窓が開き、デバイスの状態と入力メーターが出る（2026-12-13 完了。JUCE 8.0.11／VST3 SDK 3.8、ASIO 有効、VS 2019 + Windows SDK 10.0.22000、CMake 4.4.4） |
| 1 | アプリの骨格 ✅ | 起動画面（新規／開く／最近使ったプロジェクト）、`.mydaw` の読み書き、メニュー、設定画面（デバイス・バッファ・言語）、ダブルクリックで開く、About（ライセンス表示を含む。§4） | Mac 版で作った `.mydaw` を開いて保存し直し、Mac 版で開ける（2026-12-13 実装。`tests/` の互換テストは合格。Mac 版で保存した実ファイル（23 トラック）を読み込んで書き直すと、元のファイルとバイト単位で一致することを確認。関連付けは開発用に `scripts/register-file-association.ps1`） |
| 2 | 録音と再生 ✅ | 再生エンジン、トランスポート、メトロノーム、録音（24-bit WAV 直書き、遅延補正）、パンチ、ロールバック、インプットモニター、波形キャッシュ、アレンジャー表示 | 録音・再生のサンプル位置が Mac 版と一致（2026-12-13 実装。実機で再生、録音、パンチ録音、頭出し、ルーラーでの移動、Space／R／← キーを確認。2026-12-14 に、出力を記録するテスト用 VST3 をマスターに入れて、メトロノームが 120 BPM で 22050 サンプルごと（強拍は 4 拍ごと）に鳴ること、ロールバック（2 小節）で再生位置の 4 秒前から再生し、録音のクリップは再生位置から置かれることを確認。**Mac 版との録音位置のサンプル単位の比較は未確認**。§8） |
| 3 | 編集 ✅ | クリップ操作一式、複数選択、範囲選択、カット／コピー／ペースト、フェード、重なりとクロスフェード、UNDO、トラックの並べ替え、フォルダ、WAV のドロップ取り込み | README の「編集」の項目をすべて満たす（2026-12-13 実装。実機でトラック間の移動、UNDO／REDO、複製、範囲削除、マーキー、ゲイン、トリム、Alt ドラッグ、コピー／ペースト、分割、ミュート、ノーマライズ、逆再生、無音部分のトリム、フォルダの追加・開閉・ドラッグでの格納、トラック色、削除の確認、保存と読み込み直しを確認。2026-12-14 に WAV のドロップ取り込み（OLE のファイルのドラッグ。再生位置に置かれ、Recordings にコピーされる。Mac 版と同じ）も確認。「ミキサーで表示」はフェーズ 4、インストゥルメント関連はフェーズ 7。§9） |
| 4 | ミキシング ✅ | ミキサー（INSERT／SEND／コントロール）、FX チャンネル、マスター、まとめて操作、ボリュームオートメーション、CPU 表示と音飛び表示 | README の「ミキシング」の項目をすべて満たす（2026-12-13 実装。実機で FX の追加・名前変更・削除（確認とセンドの削除）、センド、フェーダー・パンのドラッグ、値の直接入力、Shift クリックでのまとめて操作（dB 差を保つ）、現在のトラック表示、マスターの [A] とマスターのレーン、オートメーションの点の追加・ドラッグ・右クリックでの削除と UNDO、ミキサーの高さ変更とたたむ／開く、「ミキサーに表示」、再生中のメーター（トラック → FX → マスター）、CPU 表示と負荷テスト表示、保存と読み込み直しを確認。2026-12-14 に、処理を止めるテスト用 VST3 で音飛びが実際に検出されて表示されること、トラックの [A] の線の点のドラッグ・追加・右クリックでの削除と UNDO、オートメーション（0 → -20 → 0 dB）が再生中に計算どおり効くこと（出力の RMS で 0.4 dB 以内）も確認。**Mac 版とのパンの数値比較は未確認**。INSERT はプラグインの一覧表示のみ（挿入・操作はフェーズ 5）、出力先とバスはフェーズ 7。§10） |
| 5 | プラグイン ✅ | VST3 の別プロセス検出とキャッシュ、挿入・並べ替え・コピー、ON／OFF（自前のバイパス）、遅延補正、状態の保存、汎用画面 | README の「プラグイン」の項目をすべて満たす（2026-12-14 実装。実機で検出とキャッシュ（音源は除外）、「＋」メニューからの挿入、プラグイン画面の表示と位置の記憶、● での ON／OFF、× での削除、同じチャンネル内の並べ替え、別チャンネルへのドラッグでの設定ごとのコピー、保存と読み込み直しでの ON／OFF とパラメーターの復元、使えないプラグイン（AU、見つからない VST3）の赤字表示とツールチップ、読み込めないプラグインの状態を保存で失わないことを確認。2026-12-14 に、2048 サンプルの遅延を報告するテスト用 VST3 を片方のトラックに入れても、両トラックの音がサンプル単位で同じ位置（クリップの位置どおり）に出ること、汎用画面（genericOnly にした市販プラグインのスライダーの操作と保持、テスト用 VST3 のボタン）、マスターの POST への「＋」からの挿入と再生も確認。**Mac 版との状態の相互読み込みは未確認**。§11） |
| 6 | 内蔵エフェクト ✅ | MyReverb、MyDelay、MyChorusPan、MyChannelStrip、MyDeEsser、MyMaximizer、MyTuner を C++ に移植（5.3 で MyExpander、MyOverDrive、MyAmbient を追加。§19） | 同じ入力で Mac 版とほぼ同じ出力（null テスト）（2026-12-14 実装。DSP と専用画面を Mac 版のソースから移植し、`tests/BuiltInTests.cpp` で各エフェクトの信号経路と、Mac 版で保存した実ファイル（内蔵エフェクト 14 個）の設定の読み込み・書き直しを確認。実機で 6 個の専用画面の表示（Mac 版の設定のまま）、再生中のメーター・スペクトラム・GR、フェーダーのドラッグと直接入力、モード切り替え、保存と読み込み直し、チューナー窓（入力の選択、モード、STROBE、CAL、設定の保存、開閉）を確認。**Mac 版の出力との null テスト（Mac 機が必要）、チューナーへの実際の音の入力は未確認**。§12） |
| 7 | MIDI ✅ | インストゥルメントトラック、MIDI 録音、SMF 読み込み、MIDI クリップ編集、ピアノロール、パラアウト、ドラムマップ、自作音源（非公開の別プロジェクトの VST3。§3）の読み込みと Mac 版プロジェクトとの対応 | README の「MIDI」の項目をすべて満たす（2026-12-14 完了。手順 1〜6 で README の「MIDI」の項目をすべて実装した。同日に手順 1〜3 を実装：インストゥルメントの読み込みと MIDI 再生、MIDI 鍵盤の入力と録音（追加／置き換え）、インストゥルメントトラック、MIDI クリップの表示と編集、SMF の読み込み。実機でクリップの表示、右クリックメニュー、複製と UNDO、移動（スナップ、別トラックへ）、左端のトリム、インストゥルメントトラックの追加、SMF の読み込み（テンポの確認）、再生でのメーター、ステータスバーの MIDI 入力表示（起動中の USB MIDI 鍵盤の接続を含む）、MIDI 鍵盤での演奏（音源の発音）、録音（追加・置き換え）と保存を確認。Ctrl+T での分割、Shift クリックで選んだ 2 つの Ctrl+J での結合、コピーと再生位置へのペースト、3 回の UNDO で元に戻ることも実機で確認した。同日に手順 4 ピアノロールとドラムマップを実装し、実機でダブルクリックでの表示、ミキサー／ピアノロールのタブ、ドラムマップによる行の並び、通常の鍵盤表示、ノートの選択・削除と UNDO（ボタンと Ctrl+Z）、鉛筆での追加、ドラッグでの移動（スナップ）、右クリックメニュー、ベロシティのレーンを確認。続けて全選択（Ctrl+A）、スウィングの適用（位置とベロシティが乱れる。幅は Mac 版と同じ 1/128 小節単位）、Qtz での開始位置のクォンタイズ、カット（Ctrl+X）とピアノロールのルーラーで動かした再生位置へのペースト（Ctrl+V）、それぞれの UNDO で元と同じ表示に戻ることを確認。同日に、試聴（鍵盤と音符のクリックで音源の画面の鍵盤が光る）、インスペクタの固定長・重なり除去・ベロシティ（固定・比率・相対）・移調・オクターブ移動、ピッチベンドのレーンへの鉛筆での書き込みも確認。同日に手順 5 ミキサーのバス・出力先・パラアウトを実装し、実機で「Bus を追加」、送り先の選択（MASTER／Bus）、再生中の Bus のメーター、再生中は送り先を変えられないこと、Bus の削除（確認と送り先の MASTER への戻り）、Mac 版のプロジェクトの出力チャンネルの表示（音源トラック名と送り先）と隠す／表示を確認。Bus の名前の変更（名前欄のダブルクリック）も同日に確認。複数出力の音源でのチャンネルの分割は、手順 6 の後に複数出力の VST3 音源で、Mac 版で出力を分けたプロジェクトの再生（各出力チャンネルのメーター）を確認した。同日に手順 6 自作音源の対応を実装し、実機で Mac 版のプロジェクトの自作音源のトラックが「使用不可」にならずに読み込まれること、Mac 版の状態が音源に戻ること、音源にトラック名が渡ること、保存した記述子が Mac 版と同じ AU のままで、状態が binary plist のままパラメーターの値を失わないことを確認。**Mac 版で Windows 保存のプロジェクトを開く確認は未実施**。§13） |
| 8 | 書き出しとファイル管理 ✅ | WAV／MP3 書き出し（LAME DLL）、録音ファイルの最適化、未使用ファイルの移動 | 書き出したファイルが Mac 版と同じ長さ・同じ内容（2026-12-14 実装。`tests/ExportTests.cpp` でサンプルレート変換、WAV（24-bit の値、16-bit のディザー）、MP3（CBR／VBR、Info／Xing フレーム）、最適化の判定と書き出し、Unused への移動を確認。実機で、マスターに 2048 サンプルの遅延のテスト用 VST3 を入れたプロジェクトを 44.1 kHz／24-bit で書き出し、10 秒ちょうど（441000 フレーム）で、音の位置がクリップの位置とサンプル単位で一致し、メトロノームが入らないことを確認。48 kHz／16-bit への変換（480000 フレーム、立ち上がりは 48000 の倍数の位置）、Mac 形式で保存された書き出し設定の読み込み、MP3 CBR 320 kbps（Info フレームとエンコーダーの遅延・詰め物の値から 441000 サンプル）も確認。最適化は、トリムした 96 kHz float のクリップ（2 つのクリップで共有）が 44.1 kHz／24-bit の 1 ファイルに、モノトラックのステレオ 24-bit がモノに、44.1 kHz／16-bit の全体を使うクリップはそのまま、元のファイルは Unused へ、フェードは保たれることを確認。未使用ファイルの移動と、同じフォルダーに別のプロジェクトがあるときの動き（最適化の拒否、別のプロジェクトが使うファイルを残す）も確認。**Mac 版で書き出した同じプロジェクトとの null テストは未確認（Mac 機が必要）**。LAME の配布方法はフェーズ 9。§15） |
| 9 | 仕上げ ✅ | 日英の翻訳、アイコン（.ico）、`.mydaw` の関連付けとインストーラー、ヘルプ（マニュアルを開く）、公開用のインストーラーと完全なソースの zip を作るスクリプト（§4）、公開するものに非公開の名前が入っていないかの確認（§3） | 配布用のインストーラーと、完全なソースの zip ができる（2026-12-14 から。アイコンとヘルプ（F1 で Mac 版と同じマニュアルの PDF）はフェーズ 1 で実装済み。LAME のソースからのビルド、C ランタイムの静的リンク、Inno Setup のインストーラーの定義、検査（非公開の名前、日本語訳の抜け）、完全なソースの zip を作った。2026-12-15 に Inno Setup 6.7.3 で `MyDAW-4.0.0-Setup.exe`（5.4 MB）を作り、現在のユーザーへのインストールで、ファイル、スタートメニュー、`.mydaw` の関連付け（種類名は日本語）、関連付けからの起動、インストール先の DLL での MP3 の選択肢、アンインストールでファイル・関連付け・スタートメニューが消えて設定が残ることを確認。完全なソースの zip を展開したフォルダーだけで、同梱の JUCE を使ってビルドできることも確認。2026-12-15 に GitHub の `ToshiSoftware/MyDAW-Windows` を公開し、`make-release.ps1` で Release v4.0.0（インストーラーとソースの zip）を出した。ログインなしでのダウンロード（インストーラーは手元と同じハッシュ）、リリースノートの ASIO のロゴを確認。**すべてのユーザーへのインストール（管理者権限）、まっさらな PC での起動は未確認**。§16） |

## 3. Mac 版ソースとの対応

各フェーズでは、Mac 版の該当ソースを読み、その振る舞いを C++ で再現します。

### Models（ほぼ OS に依存しない。最初に移植する）

| Mac 版 (`../MyDAW/Sources/Models`) | Windows 版 (`Source/Models`) | メモ |
| --- | --- | --- |
| `ProjectDocument.swift` | `ProjectDocument.{h,cpp}` | JSON のキー名・既定値・version の扱いを完全に合わせる（`juce::JSON` を使用） |
| `ProjectState*.swift` | `ProjectState*.{h,cpp}` | `ObservableObject` → 変更通知（`juce::ChangeBroadcaster` か独自の Listener） |
| `AudioTrack` `AudioClip` `MIDIClip` `FXChannel` `TrackFolder` `VolumeAutomation` `ClipLayering` `DrumMap` `DrumRollLayout` `StandardMIDIFile` `PianoRollController` `WaveformCache` `StereoPeak` `ExportSettings` `RecentProjects` `AppLanguage` | 同名の C++ クラス | `RecentProjects` は `juce::ApplicationProperties` に保存 |

### Audio

| Mac 版 (`Sources/Audio`) | Windows 版 | メモ |
| --- | --- | --- |
| `AudioEngineManager.swift`（中核、約 270 KB） | `AudioEngine` 一式 | AVAudioEngine のノード構成 → 自前の再生エンジン + `juce::AudioProcessorGraph`（インサートの連鎖）。分割して移植する |
| `AudioDeviceManager.swift` | `juce::AudioDeviceManager` のラッパー | プロジェクトごとのサンプルレート、バッファサイズの記憶 |
| `TrackRenderer` `ClipAudioProcessing` | 同名 | クリップの読み出し、フェード、クロスフェード、ゲイン |
| `AudioDiskWriter` | `juce::AudioFormatWriter::ThreadedWriter` | 24-bit WAV 直書き |
| `PluginManager` `VST3Host*` `VST3NativeInstance` `VST3AudioUnit` | `juce::AudioPluginFormatManager` / `KnownPluginList` / `PluginDirectoryScanner` | 検出は別プロセス（Mac 版と同じく落ちても本体は無事に） |
| `InstrumentHost` | VST3 インストゥルメントのホスト | |
| `PluginSwitchAudioUnit` | 自前のバイパス処理 | プラグイン側のバイパスは使わない（Mac 版と同じ理由） |
| `DelayCompensationAudioUnit` | 遅延補正 | `getLatencySamples()` の変化に追従 |
| `VolumeAutomationAudioUnit` `MonoDownmixAudioUnit` `InputMonitorAudioUnit` | `juce::AudioProcessor` の小さな部品 | |
| `ExportEncoder` | `juce::WavAudioFormat` + LAME（`libmp3lame.dll`、LGPL のため差し替え可能な DLL のまま） | |
| `AudioLoadMonitor` | `AudioDeviceManager::getCpuUsage()` と `getXRunCount()` | |
| `TunerHost` | チューナーの入力タップ | |
| `GenericAUParameterView` | `juce::GenericAudioProcessorEditor` | 3 秒応答しない場合の切り替えも再現 |
| `ObjCExceptionCatcher` | 不要 | |

### Views（SwiftUI → `juce::Component`）

| Mac 版 (`Sources/Views`) | Windows 版 (`Source/Views`) |
| --- | --- |
| `MainDAWView` | `MainDAWView`（全体の配置） |
| `TransportBarView` `AudioLoadIndicator` `MIDIInputIndicator` | `TransportBar` |
| `ArrangerView` `WaveformLaneView` `WaveformCanvas` `PreviewStretch` | `Arranger` / `WaveformLane` |
| `TrackHeaderView` `FolderHeaderView` | `TrackHeader` / `FolderHeader` |
| `MixerView` `MixerControls` | `Mixer` |
| `PianoRollView` | `PianoRoll` |
| `VolumeAutomationViews` | `VolumeAutomationLane` |
| `ProjectSelectionView` | `ProjectSelection`（起動画面） |
| `WindowCloseHandler` | `DocumentWindow::closeButtonPressed` |

### 内蔵エフェクト（`Sources/BuiltIn/MyPlugIn` → `Source/BuiltIn`）

- 各エフェクトの Kernel（DSP）と Parameter はそのまま C++ に書き直せる。Editor は `juce::AudioProcessorEditor` で作り直す。
- 元は別プロジェクト MyPlugIn。Mac 版では `scripts/sync-myplugin.sh` でコピーしている。Windows 版の DSP も、将来 MyPlugIn 側に C++ 版を置いて共有することを検討する。

### 自作音源（非公開の別プロジェクト）

- Mac 版では、作者の自作インストゥルメントを MyDAW に組み込まず、非公開の別アプリの AUv3（type `aumu`、manufacturer `MyDA`）として読み込んでいる。その名前・コード・ビルド・サンプルは公開しない（Mac 版の `scripts/check-public.sh` の単語リストで確かめている）。
- Windows 版も同じ形にする（2026-12-14 決定）。非公開のリポジトリ側で JUCE の VST3 インストゥルメントとして作り、この PC の VST3 フォルダーにだけ入れる。MyDAW-Windows（公開）はフェーズ 7 の VST3 インストゥルメントの読み込みとして扱い、個別の名前やコードを持たない。
- Mac 版のプロジェクトとの対応は、汎用の規則で行う。manufacturer が `MyDA` の AU のうち内蔵エフェクトでないものは、JUCE が manufacturer コードと plug-in コードから決まった規則で作る VST3 のクラス ID で探す。状態は Mac 版と同じ binary plist を、Mac 版の AU の識別子と `format: "binary-plist"` のまま保存し、両 OS で開けるようにする（細部は §13 の手順 6）。
- 複数出力（パラアウト）は、フェーズ 7 の汎用の仕組みで扱う。
- サンプルなどのデータは、Mac 版と同じく `ドキュメント\MyDAW` の下に置く（リポジトリには入れない）。
- 公開するもの（このリポジトリ、配布用の zip、ドキュメント）に非公開の名前を書かない。フェーズ 9 の公開用スクリプトで、Mac 版と同じ単語リストを使って確かめる。
## 4. ライセンスと公開方法（決定済み）

Mac 版と同じく GitHub でソースを公開し、Releases で配布する。ライセンスは次のとおり。

| 対象 | ライセンス | メモ |
| --- | --- | --- |
| MyDAW for Windows（このリポジトリ） | **AGPLv3**（`LICENSE`、各ソースの先頭に `SPDX-License-Identifier: AGPL-3.0-only`） | JUCE を AGPLv3 で使うため。Mac 版は MIT のまま |
| JUCE | AGPLv3 | 商用ライセンスは使わない |
| VST3 SDK（JUCE に同梱） | MIT | 3.8 以上が必要。古いと CMake が止まる |
| ASIO SDK | **GPLv3**（`licenses/GPL-3.0.txt`） | Steinberg の商用ライセンスは使わない（契約不要）。**ASIO は有効にして配布する** |
| LAME | LGPL | 差し替え可能な `libmp3lame.dll` のまま配る |
| 内蔵エフェクト（MyPlugIn 由来） | MIT | JUCE に依存しない DSP は MyPlugIn で MIT のまま共有できる |

一覧は `THIRD_PARTY_NOTICES.md`。公開時に守ること:

1. **ソースの公開**: Releases の各バージョンにタグを付け、JUCE と ASIO SDK を含む**完全なソースの zip** を Releases に添付する（フェーズ 9 でスクリプト化）。
2. **ASIO SDK（2.3.5）はリポジトリに含める**（`ThirdParty/ASIOSDK`）。各自のダウンロードに頼らない。ただし含めるのは、使う `common/asio.h`・`asiosys.h`・`iasiodrv.h`、SDK の `LICENSE.txt`、公式ロゴ（PNG／SVG）だけ（`.gitignore` で指定）。Microsoft の著作権のファイル（`combase.*` など。再配布の許可の記載なし）、サンプル、PDF は含めない。
3. **配布物に入れるもの**（フェーズ 9 でインストーラーのみに決定。§16）: `MyDAW.exe`、`libmp3lame.dll`、`LICENSE`、`THIRD_PARTY_NOTICES.md`、`licenses/GPL-3.0.txt`、`LAME-COPYING.txt`。
4. **About 画面**（フェーズ 1）: 著作権表示、AGPLv3 であること、無保証であること、ソースの URL、**ASIO Compatible ロゴ**と「ASIO is a registered trademark of Steinberg Media Technologies GmbH.」を表示する。
5. **ASIO の商標**（Steinberg ASIO Usage Guidelines 2.3.5。ASIO を既定で有効にして配布するため）:
   - About 画面（または起動画面）に ASIO Compatible ロゴを出す（§1 f）。
   - 「ASIO」に触れる Web ページ（GitHub の README、Releases のページ）とマニュアルにはロゴを載せる（§1 b・c、§4）。
   - 文書の中で最初に出る「ASIO」には ® を付け、クレジットと文書に「ASIO is a registered trademark of Steinberg Media Technologies GmbH.」を書く（§15）。
   - 「ASIO」を製品名・会社名・ロゴに組み込まない。「ASIOd」のような変形も作らない（§6・7・13）。
   - ロゴは `ThirdParty/ASIOSDK/Steinberg ASIO Logo Artwork` の公式のものをそのまま使う。
   - 「VST」は機能の説明に名前を使うだけにする。VST のロゴを使う場合は VST3 SDK の `VST3_Usage_Guidelines.pdf` に従う。
6. **更新時の確認**: JUCE・ASIO SDK・VST3 SDK のバージョンを上げるときは、ライセンスが変わっていないか確認する（いずれも 2024〜2025 年に変更があった）。

注: ASIO SDK の GPLv3 版が GPL と完全に両立するかについては正式な法的分析がまだなく、Steinberg も互換性についての助言はしていない（2025 年 10 月時点）。状況が変わったら見直す。

## 5. 決めておくこと（未決事項）

1. ~~**内蔵エフェクトの状態の形式**~~（フェーズ 6 で決定。§12）: Mac 版を変えず、Mac 版と同じ binary plist（`"<名前>Parameters"` → { identifier: 値 }）を `format: "binary-plist"` で読み書きする。
2. ~~**VST3 の状態**~~（フェーズ 5 で決定。§11）: Mac 版と同じく `IComponent::getState` のバイト列を `format: "vst3-state"` で保存する。
3. **ファイルパス**: Mac 版はクリップの `filePath` をプロジェクトフォルダーからの相対パスで保存している（`ProjectState.swift` の `relativePath(for:to:)` / `resolveClipURL`）。Windows 版も区切りは `/` で書き、読むときは `\` に変換する。相対にできない場合（絶対パス）の扱いは `resolveClipURL` の実装に合わせる。

## 6. 確認の進め方

- 各フェーズの終わりに、Mac 版で作った同じプロジェクトを両方で開き、表示・再生・書き出しの結果を比べる。
- 書き出しの比較は、同じプロジェクトを両方で WAV に書き出し、差分（null テスト）で確認する（プラグインを使わない部分は一致するはず）。

## 7. フェーズ 1 で決めたこと

- **オーディオ設定はすぐ反映**: Mac 版はデバイス・サンプルレートを変えると再起動するが、Windows 版は再起動せずに切り替える。再起動するのは言語を変えたときだけ（「保存して再起動」／「保存せずに再起動」。Mac 版と同じくキャンセルなし）。
- **プロジェクトのサンプルレート**: 開いたときにデバイスをそのレートにする（Mac 版は再起動して合わせる）。合わせられないときは Mac 版と同じメッセージを出す。
- **ASIO のロゴ**: ASIO は既定のドライバーではなく設定画面で選ぶので、ガイドラインに従い設定画面と About の両方にロゴを出す。
- **New Project の挙動**: プロジェクトを開いたまま「新規プロジェクト」を選ぶと、今の内容が新しい名前で保存される（Mac 版と同じ挙動にすることで確定）。
- **文字列**: 翻訳のキーは英語の文字列。ソース中の非 ASCII を含むリテラル（`…` など）は `tr(const char*)` が UTF-8 として扱う。`juce::String` に直接渡さない。
- **ビルド**: juceaide は非 ASCII のパス（`マイドライブ`）を読めないため、アイコンはビルドフォルダーにコピーしてから渡す（CMakeLists.txt）。

## 8. フェーズ 2 で決めたこと

- **エンジンの構成**: AVAudioEngine のノード構成の代わりに、1 つのオーディオコールバック（`Source/Audio/AudioEngine`）が全トラックを合成する。再生位置はサンプル数で数え、表示の時刻は出力遅延を引いた値。ディスクの読み込みは別スレッド（`TrackStreamer`）がリングバッファに先読みする。
- **入力チャンネル**: デバイスの入力はすべて開き、`inputChannelIndex` は開いた入力の何番目かを指す。
- **パン**: ステレオ素材のパンは仮にバランス方式（反対側を下げる）。Mac 版の AVAudioMixer と数値で比べて、フェーズ 4 で合わせる。
- **録音の配置**: Mac 版と同じく、録音ファイルには一回の録音全体が入り、クリップは `sourceStartTime` でパンチ範囲だけを使う。補正で開始が 0 より前になったときは、クリップを 0 に置いて `sourceStartTime` をずらす。
- **波形**: 粗い（512 サンプル）・細かい（64 サンプル）の 2 段のピークを裏で計算してメモリに置く。Mac 版の、最大ズームでサンプルを直接描く表示は省略した。
- **アイコン**: SF Symbols の代わりに Windows 標準の Segoe MDL2 Assets を使う。
- **ルーラー**: ズームを大きく縮めると数字が重なるが、Mac 版も同じ描き方なのでそのままにしている。
- **警告ダイアログ**: JUCE 標準の見た目（大きな半透明のアイコン）のまま。見た目の調整は後で行う。
- **後のフェーズに回したもの**: フォルダ行の表示、トラックの削除、色の変更、A（オートメーション）ボタン、MIDI 関連、チューナー、FX トラックへの送り、UNDO／REDO（ボタンは無効表示）。（フォルダ、削除、色、UNDO／REDO はフェーズ 3 で実装）

## 9. フェーズ 3 で決めたこと

- **構成**: クリップ単体の計算（トリム、フェード、分割など）は `Source/Models/ClipEditing`（テストにも含める）。選択・クリップボード・UNDO・ノーマライズ等は `ProjectStateEditing.cpp`、行（トラックとフォルダ）の並び・追加・削除・並べ替えは `ProjectStateRows.cpp`。
- **選択**: 実行中はトラックごとの集合で持ち、ファイルにはトラックごとの最初の 1 つを `selectedClipId` として保存する（Mac 版と同じ）。
- **UNDO**: クリップ・選択・オートメーションのスナップショット。内容が変わったときだけ 1 手として積む。再生中・録音中は無効、読み込むと履歴は消える。
- **ドラッグの開始距離**: SwiftUI の既定（10 pt）に合わせ、クリップの移動とトリムは 10 px、空き部分のドラッグは 3 px、ヘッダーの並べ替えは 4 px。ゲイン・フェード・カーブのつまみは押した時点から動く。クリップとテイクの下半分からの範囲選択は 1 px から（クリップで Ctrl か Shift を押しているときは 3 px）で、離したときに 3 px 未満ならクリックとして扱う（2026-12-31、Mac 版と同じ）。範囲はドラッグ中は長さにかかわらず表示し、最短に満たなければ離したときに消す（Mac 版は、最短になるまで表示しない）。
- **クリップと範囲の最短**: `ClipEdit::minimumDuration` = 0.0001 秒（2026-12-31、Mac 版と同じ。前は 0.02 秒）。範囲の切り出しは、直前の切れ目からの長さも見て、短すぎるときは切らない（音を失わない）。録音したテイクの最短と、無音部の切り取りで残す音の最短は、0.02 秒のまま。
- **トラックヘッダー**: 1 段目に名前・R・M・S・I・✕（一番低い高さでも見える）、2 段目にテイク・モノラル／ステレオ・A・音量の数字・入力、3 段目にメーター（2026-12-31、Mac 版と同じ）。
- **アレンジ画面のホイール**: Ctrl で時間方向、Ctrl+Shift で波形の縦の大きさ、Alt でトラックの高さ、Shift で横スクロール。波形の縦の大きさは、2026-12-31 に利用者の指示で Alt+Shift から変えた（Mac 版の ⌥⇧ とは違う）。
- **下のクリップのフェード**: 端が上のクリップに隠れていても、外に見えている部分があれば、長さも形も変えられる（`ClipLayering::isFadeLocked`、ひし形の位置は `curveHandleProgress`。2026-12-31、Mac 版と同じ）。全体が隠れているときは、線もつまみも出ない。
- **クリップの移動**: マウスポインタが元のトラック（テイク）の範囲にある間は横にだけ動き、外へ出ると縦にも付いていく（2026-12-31、Mac 版と同じ）。
- **チャットの文字の大きさ**: Ctrl+-、Ctrl+=、Ctrl+0（元の大きさ）。Mac 版の ⌘−／⌘=／⌘0。チャットを表示しているウインドウのどこにフォーカスがあっても効く（`ChatPanel::TextSizeKeys`）。「+」のキー（日本語キーボードでは Ctrl+;）とテンキーでもよい（Windows 版だけ）。
- **拡大した波形のサンプル**: 1 つのファイルについて、複数の範囲を同時に保持する（`WaveformSampleWindows`、2026-12-31）。Mac 版はクリップごとに 1 範囲を持つ。Windows 版はファイルごとに共有するため、1 範囲だけでは、同じファイルの別の場所を使うクリップが並ぶと互いに追い出し合い、読み直しと描き直しが続いた（波形が点滅した）。
- **Mac 版の挙動をそのまま残したもの**: 分割した右側にミュートが引き継がれない。ミュートの切り替えは UNDO の 1 手にならない。
- **取り込みのサンプルレート変換**: JUCE の `WindowedSincInterpolator` を使う。ダウンサンプリング時の折り返し防止フィルターはないため、高いレートの素材を下げると Mac 版（AVAudioConverter）とわずかに音が異なる。
- **ダイアログ**: 入力欄のあるダイアログ（無音部分のトリム、名前を付けて保存）は、最初の欄にフォーカスを置き全選択する（NSAlert と同じ）。
- **テンポ欄**: Esc で入力を取り消す（フェーズ 1 の実装では Esc でも確定されていたのを修正）。
- **自動テストでのキー入力**: この開発機は PowerToys で左 Ctrl と左 Alt を入れ替えているため、合成したキー入力では左 Ctrl が Alt として届く（アプリの不具合ではない）。

## 10. フェーズ 4 で決めたこと

- **構成**: FX チャンネル・センド・まとめて操作・オートメーションの編集は `ProjectStateMixer.cpp`。フェーダーの目盛り（`MixerScale`）、オートメーションの目盛り（`VolumeAutomation`）、聞こえるトラックの判定（`Audibility`、Mac 版の `audibility()`）はモデル側に置き、テスト（`tests/MixingTests.cpp`）にも含める。画面は `MixerView`（ミキサー）、`MixerControls`（フェーダー・パン・センド・メーター・ダブルクリック入力）、`VolumeAutomationLane`（[A] の線）、`AudioLoadIndicator`（CPU 表示）。
- **エンジンの経路**: トラックは「フェーダー × 聞こえるか → モノラル化 → インサート → オートメーション → パン → メーター → センド（パンの後）／ドライ（ソロで外れたトラックはここで無音）」。FX は「入力の音量（インサートの前）→ パン → ミュート → メーター → マスター」。マスターは「音量 → プラグイン → オートメーション → メーター」。いずれも Mac 版の接続と同じ順。
- **リアルタイム性**: トラックや FX チャンネルの増減、センドの追加・削除はグラフ全体を作り直して 1 回で差し替える（`RealtimeSwap`）。音量・パン・センド量・聞こえるかどうかは atomic で渡し、オーディオスレッドで滑らかにつなぐ。
- **オートメーション**: 線は 64 サンプルごとに読み、その間はゲインを直線でつなぐ。停止中は再生位置の値を保つ。[A] を切ると線は残したまま素通しになる。
- **メーター**: エンジンが 30 Hz でピークを集め（`AudioEngine::meters()`）、すべての画面が同じ値を読む。落ち方（0.82 倍）とピークホールド（1.5 秒）は画面側。
- **パン**: ステレオ素材はバランス方式のまま（§8）。Mac 版との数値比較はまだ行っていない。
- **CPU 表示**: コールバックの処理時間 ÷ 1 サイクルの長さ。音飛びは「1 サイクルが長さを超えた」「前のコールバックから大きく間が空いた（2 サイクル + 5 ms 超）」「デバイスの xrun 数が増えた」のいずれか。JUCE の WASAPI では xrun は入力側だけを数える。環境変数 `MYDAW_LOAD_TEST_OFFSET=70` で負荷を 70 % 上乗せして表示を確かめられる（Mac 版の `MyDAW.loadTestOffset` と同じ）。
- **ミキサーの配置**: Mac 版と同じ寸法（ストリップ幅 92、INSERT 110・SEND 80 が既定、コントロール部は最低 240）。高さ・各部の高さ・たたんだ状態は `MyDAW.settings` に保存する。マウスのホイールでストリップを横にスクロールできる（Windows のみ）。
- **後のフェーズに回したもの**: プラグインの挿入・並べ替え・画面（INSERT は一覧の表示のみ、フェーズ 5）、出力先の選択・バス・「Add Bus」・ピアノロールのタブ（フェーズ 7。OUTPUT 欄は常に MASTER と表示）。

## 11. フェーズ 5 で決めたこと

- **構成**: 検出とキャッシュは `Source/Audio/PluginCatalog`、プラグインの読み込み・処理は `Source/Audio/PluginHost`（`PluginSlot` が 1 個のプラグイン）、挿入・削除・ON／OFF・ドラッグ・状態の保存は `Source/Models/ProjectStatePlugins.cpp`、状態のバイト列の変換は `Source/Models/Vst3Preset`（テストは `tests/PluginTests.cpp`）、プラグイン画面は `Source/Views/PluginWindow`。
- **検出**: プラグインのバンドルごとに `MyDAW.exe --scan-vst3 <bundle> <出力ファイル>` を別プロセスで起動し、VST3 SDK のファクトリーから「Audio Module Class」を読み、エフェクトと音源（サブカテゴリー「Instrument」。フェーズ 7）に分ける。子プロセスはメッセージループを回したまま別スレッド（COM の STA）で読む。60 秒で打ち切る。打ち切ったもの・落ちたもの・エラーで終わったものは「プラグインなし」としてキャッシュする（Mac 版は打ち切ったものを次の起動で再試行するが、Windows ではライセンス認証の画面が出たまま止まるプラグインがあり、起動のたびに画面が出てしまうため）。キャッシュは `%APPDATA%\MyDAW\vst3-scan-cache.json`（`{"format":2,"bundles":{…}}`。形式が古ければ全部読み直す）で、モジュールファイルの更新日時が変わったら読み直す。探す場所は `C:\Program Files\Common Files\VST3` と `%LOCALAPPDATA%\Programs\Common\VST3`（深さ 4 まで）。
- **ライセンス認証のないプラグイン**: 読み込み中に認証待ちで止まるものがある（この開発機にある、ライセンス未認証の他社製リバーブ）。60 秒の打ち切りで処理され（そのあいだ裏で検出が続く）、以後はバンドルが更新されるまで読まない。テストには使わない。
- **プラグインの特定**: `bundleURL` のファイルがあればそれを使い、なければ `pluginUID`（クラス ID の 32 桁の 16 進。Mac 版と同じ書き方）で検出済みの一覧から探す。Mac で保存したプロジェクトを開いても、同じ VST3 が入っていれば UID で見つかる。
- **状態の保存**: Mac 版と同じく `IComponent::getState` のバイト列（JUCE の `.vstpreset` の 'Comp' チャンク）を Base64 にして `pluginStates` に `format: "vst3-state"` で保存する。コントローラー側の状態は保存しない（Mac 版と同じ）。読み込めていないプラグイン（Mac の AU など）の状態はファイルにあったものをそのまま残し、プロジェクトから消えたプラグインの状態は保存時に除く。コピーは新しい ID を付け、ON／OFF を含むほかの値は引き継ぐ（Mac 版と同じ）。
- **ON／OFF**: プラグイン側のバイパスは使わず、常に処理したうえで、OFF のときはプラグインの遅延分だけ遅らせた入力に 10 ms のクロスフェードで切り替える。OFF でも全体の遅延は変わらない。
- **遅延補正**: FX チャンネルの最大遅延を D として、各トラックは「自分のインサートの遅延 + D」だけ先を読み、ドライの経路は D、各 FX の戻りは「D − その FX の遅延」だけ遅らせる。マスターの遅延は表示の時刻と録音位置の補正に加える。再生開始時はその分だけ前から処理を始め（開始位置より前の音とクリックは出さない）、録音は開始位置から書く。遅延は 30 Hz のタイマーで調べ、変わったらグラフを作り直す。
- **入出力**: ステレオ 2 入力・2 出力で動くものだけを使う（サイドチェーンなどの補助バスは切る）。読み込めないものとステレオで動かないものは「使用できない」として赤字で表示する。準備したときとデバイスのサンプルレートが違う間は、処理せずに素通しにする。
- **編集できる時**: 再生中・録音中はプラグインの挿入・削除・並べ替えをしない（Mac 版と同じ）。使えないプラグインはドラッグできず、画面も開かない（Mac 版と同じ）。
- **プラグイン画面**: Windows 標準のタイトルバーの窓で、メインウィンドウを所有者にして常に手前に出す。閉じると隠して位置を覚える。手前にあるときも Space／R／← などのキー操作はアプリに渡す。専用画面のないプラグインは JUCE の汎用画面を出す。
- **終了時の確認**: プロジェクトを開いていれば、保存の有無にかかわらず終了時に「保存しますか？」を出す（フェーズ 1 から。Mac 版と同じ）。

## 12. フェーズ 6 で決めたこと

- **構成**: DSP は `Source/BuiltIn/My*.cpp`（共通部分は `MyFX`）、プロセッサーは `BuiltInProcessor`（`juce::AudioPluginInstance` として `PluginSlot` に載る）、一覧は `BuiltInCatalog`、専用画面は `Source/BuiltIn/Editor`（共通部品は `MyFXEditor`）、チューナー窓は `Source/Views/TunerWindow`。テストは `tests/BuiltInTests.cpp`。
- **識別子**: Mac 版の AU と同じ type `aufx`／manufacturer `MyDA`（0x4d794441）／subtype（`MRev`、`MDly`、`MStp`、`MMax`、`MChP`、`MTun`、`MDes`）で `.mydaw` に書く。Mac で保存したプロジェクトの内蔵エフェクトはそのまま Windows の内蔵エフェクトとして開く（逆も同じ）。MyTuner は Mac 版と同じく INSERT の一覧に出さない。
- **状態の形式**: Mac 版の AU の fullState と同じ binary plist を自前で読み書きする（`Source/Models/BinaryPlist`）。中身は `"<名前>Parameters"` の辞書（パラメーターの identifier → 値）。plist のほかのキー（AU の type など）は読んだものを書き直しでも残し、ファイルにない値は既定値のままにする。パラメーターの address と identifier は Mac 版と同じで、変えてはいけない。
- **ON／OFF**: Mac 版と同じくスロット側のバイパス（フェーズ 5 のクロスフェード）を使い、エフェクト自身のバイパスは使わない。
- **専用画面**: Mac 版の MyFXEditor（SwiftUI）の見た目とサイズを JUCE で描き直した。表示は英語のまま（Mac 版の内蔵エフェクトの画面も翻訳していない）。操作は Mac 版の ⌘ を Ctrl、⌥ を Alt に置き換える（Ctrl で微調整、Alt クリックで既定値、ダブルクリックで直接入力。ChannelStrip のグラフは Shift で微調整、Alt で Q／ニー、Ctrl クリックでゲイン 0）。値とメーターは 30 Hz で読み直す。窓の上の行に「どのチャンネルのエフェクトか」を表示する。
- **チューナー**: トランスポートバーの音叉ボタン（表示中は水色）で開閉する独立した窓。ミックスには入らず、選んだ 1 つの入力チャンネルをエンジンのオーディオコールバックから直接 MyTuner のカーネルに渡す（窓が見えている間だけ）。開くとき、選択中のトラックが録音待機中ならその入力を選ぶ（Mac 版と同じ）。キャリブレーション・モード・STROBE と入力チャンネルはプロジェクトではなくアプリの設定（`TunerParameters`、`TunerInputChannel`）に保存する。表示は 60 Hz。

## 13. フェーズ 7 で決めたこと（手順 1〜6）

- **構成**: インストゥルメントの読み込みと処理は `Source/Audio/InstrumentHost`、MIDI 入力は `Source/Audio/MIDIInputService`、再生の予定表は `Source/Models/MIDIPlaybackPlan`、録音中のテイクは `Source/Models/MIDIRecording`、SMF の読み込みは `Source/Models/StandardMIDIFile`、tick と秒の変換は `Source/Models/MIDITiming.h`、プロジェクト側の操作は `Source/Models/ProjectStateMIDI.cpp`、ステータスバーの MIDI 入力表示は `Source/Views/MIDIInputIndicator.h`。テストは `tests/MIDITests.cpp`。
- **選択**: MIDI クリップはオーディオクリップと同じ選択の集合（トラック ID → クリップ ID）に入れる。全選択・削除・複製・ミュート・Ctrl+T の分割・コピー／ペーストは両方を扱う。範囲選択があるときのコピーはオーディオだけ（Mac 版と同じ）。MIDI のペースト先はインストゥルメントトラックだけ。
- **MIDI クリップの編集**: Mac 版と同じ動き。移動は 3 px、トリムは 1 px 動かしてから始める。左右 6 px がトリムの範囲で、最短 240 tick。Alt ドラッグでコピー。結合（Ctrl+J）は聞こえる音だけを 1 つのクリップにまとめ、いちばん上のクリップの位置に置く。選択中の MIDI クリップをダブルクリックするとピアノロールで開く。
- **MIDI 録音**: 録音待機中でインストゥルメントのあるトラックが対象。追加（overdub）と置き換え（replace）はトランスポートバーのボタンで切り替え、アプリの設定 `MyDAW.midiRecordMode`（`"overdub"`／`"replace"`）に保存する（録音中は切り替えられない）。入力は 30 Hz のタイマーで取り出してクリップを伸ばし、停止時に押されたままの音を閉じる。オーディオと同時に録音しても UNDO は 1 回分。
- **SMF の読み込み**: ファイルメニューとドロップ（`.mid`／`.midi`／`.smf`）。空のトラックは捨て、テンポ（0.01 単位）と拍子が違えば合わせるかを順に確認する（非同期のダイアログ）。最初のトラックは選択中のインストゥルメントトラックに、ほかは新しいインストゥルメントトラック（名前はトラック名かファイル名）に、小節の頭からのクリップとして置く。
- **インストゥルメントトラック**: 「＋」メニューとトラックヘッダーのメニューから音源を選んで追加する（録音待機の状態で、プラグイン画面を開く）。トラック名は音源名から「メーカー名: 」と末尾の「(N->M)」を除いたもの。トラックヘッダーの入力欄に音源名を表示し、クリックで画面を開く。読み込めない音源は「(使用不可)」と表示する。プラグイン画面はエフェクトと同じ窓で音源も扱う。
- **ピアノロール（手順 4）**: Mac 版の PianoRollView を移植した。ミキサーと同じ下のパネルにタブで切り替えて表示し、選んだパネルはプロジェクトに保存しない（Mac 版と同じ）。状態と操作は `Source/Models/PianoRollController`、表示は `Source/Views/PianoRollView`、プロジェクトを要らない計算（重なりの解消、クォンタイズ、クリップの拡張、コントローラーのレーンのイベント）は `Source/Models/NoteEditing` に置き、テストする。編集はクリップの UNDO（スナップショット）に 1 回分として入る。ピアノロールがキーボードを持っている間（キャンバスをクリックした後）は、編集メニューのカット／コピー／ペースト／全選択／削除／ミュート／選択解除がノートに効き、分割・複製・結合は何もしない。ほかの場所をクリックするとアレンジャーに戻る。修飾キーは Mac の ⌘ を Ctrl、⌥ を Alt に置き換える。
- **ドラムマップ**: Mac 版と同じ JSON を `ドキュメント\MyDAW\DrumMaps\*.json` から起動中に 1 回だけ読む（MyDAW 自体はマップを同梱しない）。マップは Audio Unit の subtype と manufacturer の 4 文字コードで音源を指す。Windows では、記述子の AU コードが一致するもの（Mac 版のプロジェクト）に加え、JUCE が同じコードから作る VST3 のクラス ID（`ABCDEF01` `9182FAEB` ＋ manufacturer ＋ plug-in コードの 16 進）と pluginUID が一致する VST3 にも当てはまる。それ以外の VST3 には Windows だけのキー `"vst3ClassID"`（32 桁の 16 進。`{}` と `-` は無視）で指定できる。Mac 版は知らないキーを無視するので、同じファイルを両方で使える。
- **バス・出力先・パラアウト（手順 5）**: Mac 版の ProjectState+OutputRouting と +InstrumentOutputs を `Source/Models/ProjectStateRouting.cpp` に移した（エンジン側の経路と出力バスの有効化はフェーズ 4・7 で実装済み）。各チャンネルの出力は MASTER か、Bus（またはインストゥルメント出力チャンネルなら自分の音源トラック）のフェーダーへ送る。ループになる送り先は選べない。経路の変更とチャンネルの分割は停止中だけ。どれも UNDO の対象外（Mac 版と同じ）。出力チャンネルは行の変更のたびに音源トラックの直後へバス番号順に並べ直し、音源トラックのフォルダーに入れる（rowsDidChange と同じ）。
- **出力チャンネルの最初のパン**: ドラムマップの `outputBusPanAddresses` にあるパラメーターを、VST3 ではパラメーター ID（10 進の文字列）で探し、正規化値 0〜1 を −1〜1 として使う（パン用のパラメーターは範囲が対称である前提）。バス名がない出力は「出力 N」。
- **自作音源の対応（手順 6）**: 検出時に、VST3 インストゥルメントの pluginUID が manufacturer `MyDA` と何かの 4 文字コードから JUCE が作るクラス ID と一致すれば（`PluginCatalog::ownInstrumentSubType`）、一覧の記述子を Mac 版と同じ AU（kind `AU`、名前「メーカー名: 音源名」、type `aumu`、manufacturer `MyDA`、その 4 文字コードの subtype、componentFlags 20）にする。所在を探すための bundleURL と pluginUID は一覧の中にだけ持ち、プロジェクトに書く記述子には入れない（Mac 版と同じ形）。Mac 版のプロジェクトの記述子は同じ規則でクラス ID を作って探す。状態は手順 5 までの binary plist の扱い（JUCE の末尾の情報を除く）をそのまま使う。
- **トラック名**: 音源のトラックでは、トラック名を `AudioProcessor::updateTrackProperties` で VST3 の音源に渡す（名前が変わったときだけ）。
- **直した既存の不具合**: トラックヘッダーの入力欄の幅が 0 になり表示されていなかった（C++17 での引数の評価順の問題。幅を先に計算するようにした）。

## 14. 移植後に Mac 版と同時に加えた機能

- **MASTER レーンの折りたたみ（2026-12-14）**: トラックビューの下にある MASTER のオートメーションのレーンの見出しで、「MASTER」の左の三角ボタン（▼ たたむ／▲ 広げる。ミキサーのボタンと同じ向き）を押すと、レーンがトラックの最小の高さ（28 px。`TrackHeaderView.minimumRowHeight`）にたたまれる。広げたときは 84 px。たたんだ状態では三角・「MASTER」・[A]・dB 表示を 1 行に並べ、グラフはその高さのまま表示・編集できる。状態はプロジェクトではなくアプリの設定 `arranger.masterLaneCollapsed`（bool、既定 false）に保存するので、`.mydaw` の形式は変わらない。Mac 版（`ArrangerView.swift` の `MasterAutomationLane`、`@AppStorage`）と Windows 版（`ArrangerView.cpp` の `MasterLane`）に同じ動きで入れた。三角の描画は `Theme::paintTriangle` に移してミキサーと共有する。
- **MyMaximizer の CLASSIC／MODERN（2026-12-15）**: Mac 版（MyPlugIn の `Docs/MyMaximizer.md` §7）に加えたモードを移植した。`MaximizerModernLimiter.swift`・`MaximizerModernUpward.swift` は `MyMaximizer.h/.cpp` の `MaximizerModernLimiter`・`MaximizerModernUpward`。追加したパラメーターは `mode`（アドレス 1、0 = CLASSIC、1 = MODERN、既定 1）と `character`（アドレス 24、0〜10、既定 4）。遅延はどちらも 10 ms。
  - **古い設定の扱い**: `mode` のない保存データは CLASSIC で開く（Mac 版と同じ）。`fx::Parameter::valueWhenMissing` に「保存データにないときの値」を置き、`BuiltInProcessor::restoreState` が適用する。後から加えるパラメーターで、既定値のままだと昔のプロジェクトの音が変わるものに使う。
  - **専用画面**: ヘッダーに CLASSIC／MODERN のボタン。MODERN では ATTACK・RELEASE の代わりに CHAR を表示する。
  - **確認済み（Mac 上で JUCE 8.0.11 を使ってビルド）**: `tests/BuiltInTests.cpp` がすべて成功。Mac 版の Swift と同じ曲を処理した出力の差は、両モードの 12 条件で最大 5e-7（−146 dB 以下）。画面の表示とモードの切り替え。
  - **確認済み（Windows、2026-12-15）**: MSVC でのビルドと `-Test`（すべて成功）、ユーザーによる実機での動作確認。マニュアルの図 `docs/manual/images/plugin-mymaximizer.png`（MODERN の画面）と PDF を作り直した。

## 15. フェーズ 8 で決めたこと

- **構成**: 書き出しの変換（サンプルレート変換、WAV、MP3）は `Source/Models/ExportEncoder`、録音ファイルの最適化の判定と書き出し・Unused への移動は `Source/Models/RecordingOptimizer`（どちらも `tr()` を使わず、テストに含める。テストは `juce_audio_formats` もリンクする）。書き出しの流れとダイアログの状態は `Source/Models/ProjectStateExport.cpp`、最適化と未使用ファイルの確認・進捗・結果の表示は `Source/Models/ProjectStateFiles.cpp`、書き出しの画面は `Source/Views/MasterExportDialog`。
- **マスターの書き出し**（2026-12-26 からオフラインが既定。§17 の最後を参照。以下はリアルタイムを選んだとき）: リアルタイムで、マスターのメーターの位置（プラグインとオートメーションの後）の音を、デバイスのレートの 32-bit float の一時ファイル（`%TEMP%\MyDAW-export-*.wav`）に取り込む。取り込みはオーディオスレッドから `ThreadedWriter`（8 秒分のバッファ）で書き、ロック・確保・ファイル操作はしない。取り込む範囲は「開始位置 + マスターのプラグインの遅延」から。書き出し中はメトロノームを鳴らさず、再生・停止・移動の操作を受け付けない。取り込みが欠けたとき（バッファのあふれ、時間切れ = 範囲 + 遅延 + 4 秒）は失敗として扱う。
- **変換**: 取り込みの後、別スレッドで変換する。サンプルレート変換は自前の窓付き sinc（Kaiser β 9、零交差 64、通過帯域は低い方のナイキストの 0.96 倍）で、出力は入力 × 比の四捨五入の長さ、遅延なし。16-bit は Mac 版と同じ TPDF ディザー（xorshift32、種 `0x9E3779B9`、チャンネルごとに順に）、24-bit は丸めとクリップ。WAV は通常の PCM ヘッダー。
- **MP3**: LAME（LGPL）を `MyDAW.exe` と同じフォルダーの `libmp3lame.dll` から実行時に読み込む（静的にはリンクしない）。設定は Mac 版と同じ（ジョイントステレオ、品質 2、CBR は `brate`、VBR は `vbr_mtrh` と `VBR_q`、最後に LAME タグのフレームを先頭に書き直す）。DLL がなければ形式の選択肢に MP3 を出さない。開発機での確認には GIMP に入っていた DLL を一時的にビルドフォルダーへ置いたが、これは公開しない。配布する DLL をどう用意するかはフェーズ 9 で決める。
- **書き出しの設定**: Mac 版と同じ `masterExportFileName`（拡張子付き）、`masterExportSettings`、`masterExportFolderPath`（"." はプロジェクトフォルダー、ほかは相対パス）をプロジェクトに保存する。保存するのは一度書き出してから（Mac 版と同じ）。初めての書き出しでは、デバイスのレートが選べる値ならそれを既定にする。範囲の既定は、パンチが有効ならパンチの範囲、なければソングの開始／終了フラグ、なければ 0 から最後のクリップの終わりまで。
- **ファイル名の検査**: プロジェクト名と同じ規則（`isValidProjectName`）。同名のファイルがあれば置き換えるかを確認する。失敗・取り消しのときは書きかけのファイルと一時ファイルを消す。
- **録音ファイルの最適化**: Mac 版の `extractDecision` と同じ規則（クリップが使う部分だけ、モノトラックではモノ、レートは下げるだけ、24-bit 以下の整数はそのまま、ほかは 24-bit。3 つのチェックで個別に切れる）。同じファイルの同じ部分を使うクリップは 1 つのファイルを共有する。ファイル名は `Optimized_NNN.wav`（空のファイルで名前を確保してから書く）。レートの変換は書き出しと同じ sinc を使う。float は 32-bit、8／16／24／32 以外の整数は 24-bit で書く（JUCE の WAV の書き込みが扱える形式）。書き終えたらクリップを書き換え（トリム → ファイル → フェードの順。Mac 版の `replaceFile` と同じ）、UNDO の履歴とクリップボードを消して保存し、使われなくなった元のファイルを Unused へ移す。同じフォルダーに別の `.mydaw` があれば実行しない。進捗の窓の「キャンセル」で、それまでに書いたファイルを消して何も変えずに終わる。
- **未使用ファイルの移動**: 先に保存してから、Recordings 直下の WAV のうち、プロジェクトのクリップ・クリップボード・同じフォルダーのほかの `.mydaw` のどれも使っていないものを `Recordings\Unused` へ移す（同名があれば `_2`、`_3`…を付ける）。移したファイルを UNDO の履歴が使っていれば履歴を消す。パスの比較は大文字・小文字を区別しない（Windows のファイルシステムに合わせる）。
- **Windows だけの文言**: 保存の確認の「（⌘Z）」は「（Ctrl+Z）」にした文字列を `Windows.strings` に置いた。結果の窓の移動先は、長いパスが警告の窓で途中で切れるため、プロジェクトフォルダーからの相対パス（`Recordings\Unused`）で示す。サイズの表示は Mac 版（ByteCountFormatter）と同じく 1000 単位。
- **直した既存の不具合**: 翻訳の表が大文字・小文字を区別していなかったため、"Format" と "FORMAT" のように大小だけ違うキーが取り違えられていた（`Localization.cpp`）。

## 16. フェーズ 9 で決めたこと

- **配布の形（2026-12-14 決定）**: Inno Setup 6 のインストーラーだけを配る（zip 版は出さない）。`installer/MyDAW.iss`。すべてのユーザー（Program Files、管理者権限）か現在のユーザーだけかを最初に選べる。スタートメニューへの登録、デスクトップのショートカット（任意）、`.mydaw` の関連付け（任意、既定でオン。ProgID は開発用スクリプトと同じ `MyDAW.Project`）を行い、アンインストールで関連付けも消す。ユーザーの設定（`%APPDATA%\MyDAW`）とプロジェクトには触れない。画面は英語と日本語（Windows の表示言語で選ぶ）。開発機では、インストーラーとアンインストールが開発用の関連付け（`register-file-association.ps1`、同じ ProgID）を上書き・削除するので、試した後はスクリプトで登録し直す。
- **LAME（2026-12-14 決定）**: Mac 版の `build-lame.sh` と同じく、公式の LAME 3.100 のソース（SHA-256 を確認）からビルドする。`scripts/build-lame.ps1` が `scripts/lame/CMakeLists.txt` で x64 の `libmp3lame.dll` を作る（LAME の `Makefile.MSVC` と同じ設定: `configMS.h`、mpglib を含む、`include/lame.def` の関数を公開）。ソースは変えない。`build.ps1` がビルドのたびに exe の隣へ DLL と `LAME-COPYING.txt` を置く。ソースの tarball は完全なソースの zip に入れ（`ThirdParty/LAME`）、LGPL の条件を満たす。開発中に使った GIMP の DLL は使わない。
- **C ランタイム**: `MyDAW.exe` と `libmp3lame.dll` は C ランタイムを静的にリンクする（`CMAKE_MSVC_RUNTIME_LIBRARY`）。インストーラーで Visual C++ 再頒布可能パッケージを入れずに済む。
- **バージョン**: `CMakeLists.txt` の `project(MyDAW VERSION …)`（今は 4.1。2026-12-18 に 4.0.2 から上げた）を、exe とインストーラーのファイルのバージョン情報に使う。Mac 版の 4.0.YYYYMMDD.HHMM の形は、Windows のバージョン情報の各桁が 65535 までなので使わない。画面（トップ画面、About、起動画面）の表示だけは Mac 版と同じくビルドした時刻を付ける（例 4.1.20261218.2110。2026-12-18 決定）。`cmake/WriteBuildStamp.cmake` がビルドのたびに `generated/BuildStamp.cpp`（`AppInfo::version`）を書く。GitHub の Release のタグ（`v4.1.20261218.2110` の形）、インストーラーとソースの zip の名前、インストール済みアプリの一覧に出るバージョンも、これと同じビルド日時付きにする（`scripts/get-build-version.ps1`。exe とインストーラーのファイルのバージョン情報だけはビルド日時を含めない）。
- **起動画面（2026-12-18）**: ASIO ドライバーによってはオーディオ機器を開くのに十数秒かかり、その間何も表示されなかったため、`initialise()` の最初に小さな起動画面（`Source/Views/StartupSplash`、Mac 版の起動ダイアログの見た目と "Starting MyDAW..."）を出し、メインウインドウが出たら閉じる。メッセージスレッドがすぐ止まるので、この窓だけソフトウェア描画にして即座に描く（Direct2D は次の垂直同期まで描かない）。プラグインの検索は以前からバックグラウンドで、メインウインドウを遅らせていない。
- **MIDI クリップの新規作成（2026-12-18 決定）**: Mac 版・Windows 版とも、録音と MIDI ファイルの読み込み以外に MIDI クリップを作る方法がなかった。両方に、インストゥルメントトラックのレーンの空き部分をダブルクリックすると、その小節から 1 小節の空のクリップを作り、選択してピアノロールで開く操作を加えた（`ProjectState::createMIDIClip`、Mac は `createMIDIClip(trackId:atTime:)`。取り消しは 1 回、録音中は何もしない。[A] の線や点の上では作らない）。ピアノロールでも、矢印ツールでクリップの外（暗い所）をダブルクリックすると、そこにあるクリップを開き、なければ同じく作る（`openOrCreateMIDIClip`。中は従来どおりノートの追加）。
- **公開物の検査**: `scripts/check-public.ps1`（Mac 版の `check-public.sh` と同じ役目）。単語リストは非公開なので、リポジトリには置かず場所も書かない（`-WordsFile`、環境変数 `CHECK_PUBLIC_WORDS`、またはこの PC だけの `%LOCALAPPDATA%\MyDAW-Windows\check-public-words.path`）。リポジトリのテキストのファイルと、配布するファイル（exe と DLL は 4 文字以上の ASCII／UTF-16 の文字列）を、Mac 版と同じく大文字・小文字を区別して調べる。exe には JUCE の文字列（General MIDI の音色名、プラグインのホスト名）が入っていてリストの語に当たるため、JUCE のソースに同じ文字列リテラルがあるものは「JUCE 由来」として表示だけする（2026-12-15 了承）。MyDAW 自身のソースは別に調べているので、この例外で見逃すことはない。
- **日本語訳の検査**: `scripts/check-strings.ps1` が、ソースの `tr("…")`／`trFormat("…")` のキーが 2 つの .strings にあるかを調べる。Windows だけの文字列（"Select All"、"Deselect"、"No Device"）の訳を `Windows.strings` に足した。
- **完全なソースの zip**: `scripts/make-source-zip.ps1`。リポジトリの公開するファイル（.gitignore と同じ規則）に、ビルドに使った JUCE（`ThirdParty/JUCE`）と LAME の tarball を加える。展開したフォルダーだけで `build.ps1` が通る。
- **まとめて作る**: `scripts/make-installer.ps1` がビルドとテスト、配布物の収集、2 つの検査、インストーラーのコンパイル、ソースの zip を順に行い、どこかで失敗したら止まる。出力は `%LOCALAPPDATA%\MyDAW-Windows\release`。
- **GitHub での公開（2026-12-15）**: リポジトリは `ToshiSoftware/MyDAW-Windows`（公開、ブランチ main）。Mac 版と同じく git のフォルダーは Google ドライブの外（`%USERPROFILE%\GitRepos\MyDAW-Windows.git`）に置き、作業フォルダーの `.git` はそこを指すファイルにする。コミットの作者は GitHub の noreply アドレス。`.gitattributes` でテキストを LF に統一し（ソースの zip と同じ）、`ThirdParty` と `.strings` はそのままのバイトで保存する。英語の `README.md`（GitHub のトップに表示）と日本語の `README_jp.md` を置く。`scripts/make-release.ps1` が、コミット済み・push 済みであることを確かめてから `make-installer.ps1` を実行し、`gh release create` でタグ `v<バージョン>` を付けてインストーラーとソースの zip を添付する。リリースノートは英語で、ASIO のロゴと商標の表記、コード署名がないこと（SmartScreen の警告）を書く。
- **Windows 版の操作マニュアル（2026-12-15）**: Mac 版の `docs/manual/OperationManual_jp.html`・`_en.html` をもとに Windows 版へ書き直し、`docs/manual` に置く。直したところ: インストールと SmartScreen、保存のダイアログ、キー（⌘→Ctrl、⌥→Alt、⇧→Shift）、エクスプローラー、VST3 だけ（検出のフォルダー、ライセンスの画面で止まるプラグイン）、設定（オーディオドライバー、ASIO コントロールパネル、変更はすぐ反映、再起動は言語だけ）、Windows の既定のデバイスを変えないこと、トランスポートの 🎹 ボタン（番号が 1 つずつずれる）、メニューバー、ミキサーの送り先、ドラムマップの `vst3ClassID`、困ったとき、Mac 版とのやり取り。画面の画像（PNG、番号入り）は Windows で撮り直した。撮影にはユーザー名の入らない `C:\Users\Public\Documents\MySong` のデモ用プロジェクトを使い、インストール済みのプラグインの一覧は写さない。模式図（clip・selection・punch の SVG）は Mac 版と同じものに Windows のフォントを足した。表紙と第 17 章に ASIO のロゴと商標の表記を入れる。PDF は `scripts/make-manual.ps1`（Edge のヘッドレス印刷）で作ってコミットし、インストーラーが `MyDAW.exe` の隣に入れる。F1（ヘルプ → MyDAW ヘルプ）は、表示言語のその PDF を開き、なければ（開発中のビルド）GitHub の同じファイルを開く。`make-release.ps1` は PDF を Release にも添付する。
- **4.0.1（2026-12-15）**: トラックヘッダのトラック名・フォルダ名と、ミキサーの文字（フェーダーの目盛りと値を除く）を 1 段階（1 pt）大きくした（ユーザーの指示）。マニュアルの画面の画像（overview・track-header・folders・mixer-strip）を撮り直した。
- **4.0.2（2026-12-15）**: マニュアルの画面の画像（overview・settings-dialog）に写っていた、この PC のオーディオ・MIDI 機器の名前を一般的な名前（USB ASIO Driver、USB MIDI In、MIDI Keyboard）に置き換えた。4.0.1 の配布物には置き換え前の画像が入っていたため、4.0.2 として出し直した。
- **4.1（2026-12-18）**: 起動画面、ビルド日時付きのバージョン表示（Release のタグとファイル名も）、最大まで拡大したときの波形を生のサンプルで描く（Mac 版と同じ）、インストゥルメントトラックの空き部分とピアノロールのクリップの外のダブルクリックで MIDI クリップを作る（Mac 版にも追加）。
- **アップデートの確認（2026-12-19、Mac 版 Update4 for V4.1 に合わせて）**: ヘルプ → アップデートを確認…（`Source/Models/UpdateChecker`）。GitHub の API（`repos/ToshiSoftware/MyDAW-Windows/releases/latest`）の `tag_name` を `AppInfo::version` と比べる（リリース部分を数値で、続けてビルド日時を比べる。4.0.2 のような 3 桁にも対応）。新しいときは「ダウンロードページを開く」「リリースノート」「あとで」。起動時にも 1 日 1 回（設定 `UpdateCheckLastDate`）調べ、新しいときだけ知らせる。起動時の案内はモーダルにせず、MyDAW が手前にあるときにメインウインドウの上部中央に重ねる枠（`Source/Views/UpdateNotice`、Mac 版はシート）で出す（Mac 版で、後ろに隠れたモーダルの案内が終了まで止めたため）。テストは `MyDAW.exe -UpdateCheckTestVersion 4.0`（または設定 `UpdateCheckTestVersion`）。リリースノートはリポジトリ直下の `ReleaseNotes_jp.md`・`ReleaseNotes_en.md`（全バージョン、最新版に「（最新版）」「(Latest)」）。GitHub のリリースの説明には変更点を書かず、`make-release.ps1` がリリースノートへのリンクだけを入れる（最初の見出しの X.Y がバージョンと合わないと止まる）。変更のたびに両方へ追記し、バージョンが上がったら新しい項目を先頭に作る。

## 17. 5.0 で決めたこと（2026-12-22〜23、Mac 版 V4.2〜V5.0 の移植）

Mac 版の V4.2（コードトラック、ルーラーの拍の番号、外部操作）と V5.0（Claude チャット、オートメーションの曲線、プリセットのガイド）をまとめて移植し、Windows 版は 4.1 から 5.0 に上げた（Windows 版の 4.2 は出していない）。コードは Mac で書いて Mac の上の確認用ビルド（JUCE の非 Windows 部分のコンパイルとモデルのテスト）を通し、2026-12-23 に PC でビルドして動作を確認した（Win32 の部分：名前付きパイプ、Claude Code の起動、`mydaw-mcp.exe` を含む）。確認の手順は `docs/HANDOVER_2026-12-22_V5.0_jp.md`。

- **`.mydaw`**: `chordTrack`（`{"chords":[{"id","startBeat","lengthBeats","name"}]}`）とオートメーションの点の `curve`（-1〜1、0 は書かない）を Mac 版と同じキーで読み書きする。`tests/fixtures/full_v5_chords.mydaw` で往復を確かめる。
- **外部操作の通信**: Mac 版の Unix ソケットの代わりに、名前付きパイプ `\\.\pipe\MyDAW-control`。DACL は実行中のユーザーの SID だけ（`D:P(A;;GA;;;<SID>)`）、`PIPE_REJECT_REMOTE_CLIENTS`、最初のインスタンスは `FILE_FLAG_FIRST_PIPE_INSTANCE`（取れないときは別の MyDAW が動いているとみなし、1 秒ごとに 30 回まで取り直す）。1 行 1 件の JSON-RPC 2.0（Mac 版と同じ）。各行はメッセージスレッドで実行し、結果を待ってから次の行を読む。1 行は 32 MB まで。
- **コマンド**: Mac 版の `docs/AI_CONTROL_PLAN_jp.md` の全コマンドを `Source/Control/*Commands.cpp` に移植した。名前・引数・結果・エラーコードは Mac 版と同じ。違いは、プラグインが VST3 であること（パラメーター番号は VST3 のパラメーター ID、値は 0〜1。内蔵エフェクトは Mac 版と同じ単位）、プリセットは VST3 のプログラム、`view.screenshot` は JUCE のスナップショット（PNG）、`analyze.*` は自前の BS.1770 の実装。ガイドは `ドキュメント\MyDAW\AIGuides\<名前>.md`。
- **中継**: `Tools/mydaw-mcp`（`mydaw-mcp.exe`、juce_core のコンソールアプリ）。Mac 版の `mydaw-mcp` と同じ MCP stdio サーバーと CLI（`ping` / `list` / `call` / `state`）。MCP のツールの呼び出しで MyDAW が動いていなければ、横の `MyDAW.exe` を起動して 30 秒まで待つ（CLI と、初期化・ツールの一覧では起動しない。Mac 版と同じ）。ビルドで `MyDAW.exe` の横にコピーし、インストーラーも同じ場所に入れる。`juce_add_console_app` の `PRODUCT_NAME` はファイル名にならないので、`OUTPUT_NAME "mydaw-mcp"` で名前を付ける（ターゲット名は `MyDAWRelay`）。設定の「Claude Code 用の登録コマンドをコピー」は PowerShell 用（パスに空白があれば `& '…'`）。
- **ログ**: `%LOCALAPPDATA%\MyDAW\Logs\Control.log`（1 MB を超えたら古い半分を捨てる）。
- **チャット**: 利用者の Claude Code（`claude.exe`）を `CreateProcessW`（`CREATE_NO_WINDOW`、パイプ 3 本、環境変数 `MYDAW_CHAT=1`）で起動し、Mac 版と同じ stream-json でやり取りする。探す場所は `%USERPROFILE%\.local\bin`、`.claude\local`、PATH、npm、VS Code／Cursor の Claude Code 拡張機能の `native-binary`。見つからないときは `irm https://claude.ai/install.ps1 | iex` を案内する。MCP の設定は `%APPDATA%\MyDAW\chat-mcp.json`、履歴は `%APPDATA%\MyDAW\ChatHistory\<UUID>.json`（Mac 版と同じ形式、200 件まで）。「確認せずに行う」の許可には `PowerShell` も入れる。表示方法は設定 `MyDAW.chatLayout`（overlay／docked／floating）、別ウインドウの位置は `MyDAW.chatWindowBounds`。文字の大きさのショートカット（Mac 版の ⌘−／⌘=）は付けていない。
- **トランスポートバー**: 右端に AI ランプ（外部操作が ON のときだけ）、ルーラー切替、チャットボタン（Ctrl+Shift+C）。マニュアルの図 3-2 の右側の画像に番号 19・20 を追加した。
- **設定の画面**: 外部操作の項目で縦に長くなりすぎた（2560×1440 の画面で 1281 px）ため、2 列にした（2026-12-23、Windows 版だけ）。左に環境・オーディオ・補正、右にその他・外部操作（AI）、間に縦線、ボタンは右下。幅は 1010 px（列 452 px ×2）、高さは 779 px。画面に入りきらないときのスクロールは残す。マニュアルの図 17-1 も撮り直した（番号 11〜16 は右の列）。
- **チャットの入力欄**: Enter（または送信ボタン）で送ったら入力欄を空にする。入力欄にフォーカスがある間は下書きを入力欄に書き戻さない作りのため、送信が受け付けられた時点で `ChatPanel::submitInput()` が空にする（送れなかったときは残す）。
- **書き出し中のカーソルと表示**（2026-12-26、Mac 版の修正に合わせた。`docs/HANDOVER_2026-12-25_ExportPlayhead_jp.md`）: 自動スクロールが ON なら、書き出し・`transport.play` の `from`・`transport.locate` の開始位置が画面の外のとき、そこを表示してから始める（`ProjectState::revealPlayhead`）。書き出しが終わる（キャンセルも）と表示も元に戻す。`export.mix` の途中で利用者が再生／停止・録音・Rewind・ルーラーを操作したら、書き出しを中止してファイルを残さない（`interruptControlExport`、`export.status` の `error` は英語の固定文）。ファイルメニューの書き出しは従来どおりダイアログのキャンセルで止める。
- **オフライン書き出し**（2026-12-26、Mac 版に合わせた。`docs/HANDOVER_2026-12-26_OfflineExport_jp.md`）: 既定はオフライン、ダイアログの「書き出し方法」と `export.mix` の `real_time` でリアルタイムを選べる（`ExportSettings::rendersInRealTime`、Mac 版と同じキー。false のときは書かない）。エンジンをデバイスから外し（`removeAudioCallback`）、専用スレッド `AudioEngine::OfflineRender` が 512 フレームずつ同じコールバックを呼ぶので、このスレッドが「オーディオスレッド」になる。Mac 版の仮想のホスト時刻（`RenderHostClock`）は、位置をフレームで渡す Windows 版には要らない。プラグインは `setNonRealtime` と再 `prepare` で切り替える（VST3 の `kOffline`）。ディスクが間に合わないブロックは無音にせず待つ（`BlockWait`、最長 30 秒）。開始前に 0.5 秒を 512 フレームの倍数に切り上げた長さだけ空回しする（倍数でないと、決まった長さで区切って処理するプラグイン（Dexed は 64 フレーム）で、音の出る位置がリアルタイムとずれる。2026-12-26 に PC で見つけて直した）。MyDAW 自身の音源が音色を読み込んでいる間は始めない（`Source/Audio/SoundLoading.h`、最長 5 分、`export.status` の stage は `loading_instruments`）。
- **終了の確認とタイトルバーのアイコン**（2026-12-26、Windows 版だけ）: アイコンのダブルクリックで閉じると、ボタンが押されたまま閉じる要求が届き、離した通知は MyDAW に届かない。JUCE がボタンを押したままと思い込み、確認のダイアログがマウスの動きをドラッグとして受けてカーソルについて動いた。`systemRequestedQuit` は、ボタンが実際に離されるまで待ってから（`ModifierKeys::getCurrentModifiersRealtime` で読み直し、古い状態も消える）ダイアログを出す。
- **バージョン 5.1**（2026-12-26）: 5.0 の公開（2026-12-23）のあとに入れたオフライン書き出し、AI の書き出し中のカーソル、終了の確認の修正を 5.1 として出す（`CMakeLists.txt` の `project(... VERSION 5.1)`、リリースノートの 5.1 の節、マニュアルの表紙）。Mac 版は 5.0 のまま（オフライン書き出しと書き出し中のカーソルは Mac 版の 5.0 に入っている。終了の確認の修正は Windows 版だけ）。
- **クリップの上下の順**（2026-12-26、Mac 版 Update3 for V5.1 に合わせた。`docs/HANDOVER_2026-12-26_ClipLayerOrder_jp.md`）: 右クリックの「このクリップを最上位にする」「隠れているクリップを最上位にする」と `clip.bring_to_top`。編集で新しくできたつなぎ目にフェードがなければ、`endClipEdit` が 10 ms を同じ UNDO の手順で付ける（`ClipLayering::addSeamFades`）。分割しただけの端、編集の前からあるフェードなしのつなぎ目、すでにあるフェードは変えない。テストは `tests/LayeringTests.cpp`。

## 18. 5.2 で決めたこと（2026-12-27、Mac 版 Update4 for V5.1〜Update1 for V5.2 の移植）

仕様は Mac 版の `docs/TAKES_PLAN_jp.md`。Mac の上で実装した。PC では 2026-12-27 に MSVC のビルドと `-Test`、外部操作によるテイクの基本動作（録音、S の切り替え、コピー、書き出し）を確認した。マウスとキーの操作の確認は残っている（`docs/HANDOVER_2026-12-27_Takes_jp.md`）。

- **テイクの持ち方**: テイクは kind `take` のトラックで、`parentTrackID` が親のトラック、`outputBus` が番号。ファイルは version 8（`areTakesShown`、`armedTakeNumber`、クリップの `sourceTakeNumber`）。保存するときは「Vocal 01」という名前のミュートしたトラックにするので、5.1 以前で開いても音は変わらず、保存して戻ってきてもテイクに戻る（`Takes::prepareLoaded`／`forSaving`）。
- **エンジン**: テイクはチャンネルを持たない。親のトラックの再生計画を、S が ON のテイクのクリップから作る（`Takes::playedTrack`）。そのためエフェクト、フェーダー、書き出しは親のトラックのものがそのまま使われる。録音先のファイル名だけ「Vocal_02_001.wav」のようにテイクの番号が付く。
- **トラックへのコピー**: 再生と同じ計算（`TrackPlaybackPlan::mix`）で範囲を 32-bit float の WAV に書く。編集していない 1 つのクリップだけの範囲なら、ファイルを作らず元のファイルを参照する（`untouchedClip`）。
- **範囲の反転表示**: JUCE には差の合成がないので、見えている部分のレーンを画像に描き直し、色を反転して重ねる（`Lanes::paintInverted`）。
- **上下の順の番号**: 1 がいちばん下。オーディオと MIDI の両方に出す。MIDI クリップにも「最上位にする」を追加した。
- **トランスポートバーの幅**（2026-12-27、Windows 版の修正。Mac 版は Mac で修正する）: 右側が固定の幅で、狭いとチャットボタンから切れていた。`TransportBar::resized` で、スライダーを 40 まで縮め、それでも足りなければ波形、トラックの高さ、横の拡大のスライダー、形式、拍子、拡大・縮小ボタン、ルーラー切替、AI ランプの順に隠す。チャットボタンはいつも残す。
- **Shift＋ドラッグ**: 時間の位置を変えずに移動する（オーディオ・MIDI とも。Alt と一緒ならコピー）。
- 外部操作は `take.*` を追加し、`clip.*`・`range.*`・`analyze.clip` に `take`、移動と複製に `to_take` を足した。

## 19. 5.3 で決めたこと（2026-12-28、Mac 版 Update7 for V5.2〜Update2 for V5.3 の移植）

仕様は Mac 版の `docs/CHANNEL_METER_PLAN_jp.md`（チャンネルメーター）と、MyPlugIn の各エフェクトのソース。Mac の上で実装し、Mac 上の確認用ビルドでテストした。PC でのビルドと確認は同じ日に行った（結果と、確認していないことは `docs/HANDOVER_2026-12-28_V5.3_jp.md`）。

- **新しい内蔵エフェクト**: MyExpander、MyOverDrive、MyAmbient。DSP は `Source/BuiltIn/My*.{h,cpp}`、画面は `Source/BuiltIn/Editor/*Editor.cpp`。識別子、パラメータの番号、状態の形式は Mac 版と同じ。同じ入力での Mac 版（Swift）との差は最大で 5e-7 以下。
- **MyChannelStrip の STEREO**: ø L／ø R、L⇄R、WIDTH。初期値では何も計算しないので、これまでのプロジェクトの音は変わらない。
- **エフェクトの絵**: MyReverb と MyDelay の絵は `Source/BuiltIn/Editor/Pictures.{h,cpp}`。
- **チャンネルメーターの経路**: 開いているチャンネル 1 本だけ、入口（フェーダーとインサートの前）と出口（すべての後）の音を、ロックのないリング（`ChannelMeterCapture`）へオーディオスレッドが写す。計算は専用のスレッド（`ChannelMeterAnalyzer`、30 Hz）で行う。画面を閉じている間は写さない。
- **ラウドネス**: K 特性のフィルターは `Source/Models/KWeighting.h` に出し、AI 用の分析（`AudioAnalysis`）と共用する。
- **メーターの画面**: `ChannelMeterHost` が 1 つだけ持ち、`MainDAWView` がミキサーより先に作る（ミキサーが参照するため）。チャンネルがなくなると閉じる。
- **スクロールバー**: つまみの長さと、横のクリックでの移動は、JUCE の標準のままで Mac 版と同じ。色を灰色にし、全体が見えているときは横のつまみを隠す。
- **縦スクロールバーと下の欄の高さ**（2026-12-28、Mac 版 Update4 for V5.3 に合わせた）: ピアノロールの右端に縦のバー（`PianoRollView::rowsScrollBar`、音符の行の横だけ）。トラックの画面の縦のバーは前からあり、太さ、色、つまみを隠す条件を横のバーとそろえた。ピアノロールの下の欄の高さは、タブの右の空き（`Canvas::laneHeightHandle`）のドラッグで 40〜160（標準 80）。設定 `pianoRoll.laneHeight` に残す。低いパネルでは、標準の高さを下限に縮める（`velocityHeight()`）。
- **拍と時間の切り替え**: 専用のボタンをなくし、TIME の数値の上に置いた透明のボタンで切り替える。§18 の「隠す順」からルーラー切替がなくなった。
- **クリップの右クリックメニュー**: ファイル名の前に上下の順の番号 `[2]` を付ける。

## 20. 5.4 で決めたこと（2026-12-28、Mac 版 Update6 for V5.3〜Update1 for V5.4 の移植）

仕様は Mac 版の `docs/FOLDER_GROUP_PLAN_jp.md`（グループフォルダ）。Mac の上で実装し、PC でビルドと確認を行った（結果は `docs/HANDOVER_2026-12-28_V5.4_jp.md`）。

- **保存するもの**: `TrackFolderDocument::isGroup` だけ（JSON の `isGroup`。なければ OFF）。形式の版は 8 のまま。開くときに、トラックごとのテイクの番号がそろっていなければ、グループを OFF にする（`FolderGroup::validate`）。
- **分け方**: 画面や音声に関係しない規則は `Source/Models/FolderGroup.{h,cpp}`（`tests/FolderGroupTests.cpp` で確かめる）、操作は `ProjectStateFolderGroup.cpp`。
- **相手の探し方**: クリップに印は付けない。同じ段（トラック自身か、同じ番号のテイク）にあり、開始と終了の差が 1 ms 以内のクリップを、そのつど相手にする。
- **選択と編集**: 選択を相手まで広げるので、選択に対する操作はそのまま全トラックに効く。フェード、カーブ、音量、端のドラッグは `beginClipHandleEdit`／`editClipHandle`／`endClipHandleEdit` を通す。取り消しは 1 回分。
- **ノーマライズ**: 1 クリップ用の `normalizeClip` をやめ、`normalizeClips` にまとめた。グループでは音量の差を保つ。
- **確認のダイアログ**: Mac 版と違って答えを待たずに戻るので、答えたあとの処理で状態をもう一度確かめる。トラックの移動は `confirmMove(トラック, フォルダ, 移動の処理)` に渡す。
- **レート変換の読み始め**（Windows 版だけの修正）: `ClipReader::readConverted` は、変換フィルターの遅れ（素材の 100 サンプル）と 1 サンプル未満の端数を合わせてから読み始める。以前は、機器とレートの違うファイルが約 2.27 ms 遅れ（44.1 kHz → 48 kHz）、読み始める場所によってトラック間が最大約 1 サンプルずれた。無音での穴埋めや「トラックへコピー」で作るファイルにも、この遅れが入っていた。
- **トラックの高さの倍率**（移植漏れの修正）: `setTrackHeightScale` は、先に全トラックとテイクを標準の高さに戻す。スライダーはカレントトラック、Alt＋ホイールはポインターの位置を保つ（`ArrangerView::zoomTrackHeight`）。Mac 版と同じ。
- **波形の棒の位置**（Windows 版だけの修正）: 棒の左右の端は `pixelColumns` で画面の画素にそろえる。表示スケールが 125 % や 150 % のとき、境目が画素の途中に来ると縦の縞に見えるため。
- **狭いときの表示**（Windows 版だけの修正）: 低い行のメーターは、文字を残してバーを細くする（12 px 未満ではバーだけ）。短いフェーダーの目盛りは、重なる数字を省く（優先順は `MixerScale::ticks` の並び）。
- **緑色の四角**: `FolderHeader.h` の `GroupMark`。色は [G] と同じ。
- **外部操作**: 命令と結果の形は Mac 版と同じ（Mac 版の `docs/AI_CONTROL_PLAN_jp.md` §5.17）。`track.move` で、すぐ上のフォルダへ入れても入らなかった不具合も、Mac 版と同じく直した。
- **異常終了と書き込みの失敗**（2026-12-28 の総点検。Windows 版だけの修正）:
  - プロジェクトの保存は `SafeFile::replaceWithText`（書けた量を確かめてから置き換える）。`juce::File::replaceWithText` は書き込みの失敗を無視するので、失ってはいけないファイルには使わない。
  - `ThreadedWriter` に渡す書き込みは `CheckedWriter` で包み、失敗を覚えておく。録音は約 5 秒ごとに WAV のヘッダーを更新する。録音を始められないときは再生も始めない（`AudioEngine::recordingStart`）。
  - 録音中は保存しない（終了と再起動では `stopRecordingAndSave`）。再生・録音中と最適化中は、別のプロジェクトを開かない（`canOpenProject`）。
  - `juce::Thread` は例外を黙って捨てるので、終わりを知らせるスレッドは自分で受け止める。
  - 終了処理の最後にプロセスをすぐ終える（`ProcessUtils::exitNow`。Mac 版の `_exit(0)` と同じ理由）。
  - 極端な値（2026-12-29、Mac 版の総点検から）: 位置は `Units::secondsFrom` で `ProjectFileLimits::maximumSeconds`（1e8 秒）まで。目盛りの番号が `int` に入らないと描画が終わらないため、`setCurrentTime` と `setTimelineScrollTime` でも収める。プロジェクトを開くときは、拍を 1e8、入力チャンネルを 1023 までにする。`Params::isNumber` は無限大を数値として扱わない。
  - `TrackPlaybackPlan::write` は、4 GB に収まらない範囲をファイルを作る前に断る（`fitsOneFile`）。
  - メインスレッドからプラグインを呼ぶところは `guardedPluginCall`（`Audio/PluginGuard.h`）で包み、C++ の例外を受け止める。`InstrumentSlot` は失敗しても必ず `resume` する。`prepare` に失敗したプラグインは、次に準備できるまで処理しない。`processBlock` とアクセス違反は対象外。
  - 異常終了の記録と自動保存は 5.5 で追加した（§21）。
  - 残り: Mac 版の録音の最適化も、保存の失敗を見ずに元のファイルを移す。

## 21. 5.5 で決めたこと（2026-12-29、Mac 版 Update1・Update2 for V5.5 の移植）

仕様は Mac 版の `docs/AUTOSAVE_PLAN_jp.md`。Mac の上で実装し、PC でビルドと確認をした。結果と残りの確認は `docs/HANDOVER_2026-12-29_V5.5_jp.md`。

- **同じにしたもの**: `autosave` フォルダ、ファイル名、`autosaveOf`（自動保存だけが持つ。形式の版は 8 のまま）、間隔と個数の範囲、保存しない条件、報告の選択肢と標準の決め方。Mac 版の自動保存を Windows 版で開くことも、その逆もできる。
- **保存する内容**: 手動保存と自動保存は `ProjectState::makeProjectDocument` を共用する。変更の有無は `ProjectDocument::contentJSON`（表示の項目を除いた JSON）で比べる。
- **保存する時期**: `AutosaveController` が 1 秒ごとに調べる。再生と録音の停止では、録音したクリップが入ってから調べる。モーダルの画面（確認、設定、メニュー）が出ている間は待つ。
- **異常終了の印**: `%APPDATA%\MyDAW\Sessions\<プロセス ID>.json`。Windows はプロセス ID を使い回すので、プロセスの開始時刻も比べる。消すのは `shutdown` の先頭と、再起動を始めたとき。
- **PC のシャットダウン**: 終了の確認に答えないまま Windows が MyDAW を終わらせると、異常終了として扱う（保存するかどうかが決まっていないため）。
- **報告の画面**: `AlertWindow` を使う。JUCE は、モーダルの画面が出ている間、ほかのウインドウの「閉じる」を無視するので、`canModalEventBeSentToComponent` でメインウインドウの「閉じる」だけを通す。答えずに終了すると、次の起動でもう一度出る。答えるまでは、プロジェクトを作ることも開くこともできない。
- **クラッシュレポート**: Windows エラー報告（`Microsoft\Windows\WER` の `ReportArchive` と `ReportQueue`）と `CrashDumps` から、名前に `MyDAW.exe` を含む、その回に開いたあとのものを探す。
- **ファイル名の文字**: Mac から来る名前は分解形（NFD）のことがあるので、比べる前に `UnicodeText::precomposed` で合成形（NFC）にする。JUCE の `convertToPrecomposedUnicode` は Mac 専用で、Windows では `NormalizeString` を使う。
- **移植しないもの**: 異常終了のあとに機器の設定を元に戻す処理。Windows 版は Windows の既定の機器を変えない。`--recover` も不要（サンプルレートの変更で再起動しないため）。
- **設定にない入力**: `TrackDocument::hasInput`。録音は `RecordingStart::missingInputs` で断り、外部操作には同じ文をエラーで返す。`project.get_state` は `inputMissing` を付ける。インプットモニターは無音にする（以前は入力 1 が鳴った）。
- **入力の名前**（Windows 版だけ）: 入力のメニューに ASIO ドライバーの名前を付ける（`ProjectState::inputOptions`）。ドライバーは、端子のない仮想の入力（PC の音のループバック）も入力として数える。実際に録音できるので、選べるままにした。
- **入力メーター**: もとから 64 チャンネルまで動く（Mac 版の 8 チャンネルの制限はなかった）。開くチャンネル数に合わせて 256 にした。

## 22. 5.6 で決めたこと（2026-12-30、Mac 版 Update4 for V5.5〜Update1 for V5.6 の移植）

Mac の上で実装した。PC でビルドと確認をした。結果と残りの確認は `docs/HANDOVER_2026-12-30_V5.6_jp.md`。

- **同じにしたもの**: MIDI ファイルの書き出し（場所、ファイル名、中身）、下の欄のタブと選べるコントロール、設定に保存する ID、点の選択と移動の決まり、クォンタイズの強さ、レガート、複製の間隔、ベロシティの比率、サスティンのノートへの反映、MIDI モニターの表示。
- **欄の種類**: `NoteEditing::Lane` は、ベロシティ・ピッチベンド・アフタータッチが負の値、CC は番号そのもの。イベントを扱う処理は `NoteEditing.*` に置き、画面なしでテストする。
- **点の選択**: ノートと点は同時に選ばれない。点の選択は、選んだときのクリップ・欄・イベントと一緒に持ち、ほかの操作（元に戻す、録音など）でイベントが変わったら無効にする（番号がずれるため）。
- **MIDI ファイルの書き込み**: 外部操作の `midiclip.export_smf` にあった処理を `StandardMIDIFile::write` に移し、メニューの書き出しと共用する。
- **メニュー**: 「ウインドウ」メニューを新しく作り、MIDI モニターを置く。Mac 版のほかの項目（しまう、拡大／縮小など）は Windows の標準の操作があるので入れない。
- **MIDI モニター**: `MIDIMonitorFeed` は MIDI 入力のスレッドで書き、画面が 50 ミリ秒ごとに取り出す。オーディオのスレッドは通らない。画面を閉じている間は何も記録しない。
- **＊の判定**: クリップを開いたときと内容が変わったときだけ調べる（描画のたびには調べない）。
- **破線の描画**: 隠れた部分の線は、見える範囲だけを破線にする。長い線をすべて破線に刻むと重いため。
- **フォント**: タブの ◀ ▶ は文字ではなく図形で描く（フォントによって形や幅が変わるため）。

## 23. 6.0（テンポ・拍子の途中変更）で決めたこと（2026-12-30、Mac 版 Update3〜13 for V5.6 の移植）

仕様は Mac 版の `docs/TEMPO_MAP_PLAN_jp.md`。Mac の上で実装し、PC でビルドと確認をした。結果と残りの確認は `docs/HANDOVER_2026-12-30_V6.0_jp.md`。

- **同じにしたもの**: テンポと拍子の計算、クリップの伸縮、伸縮した音のファイル名、プロジェクトの形式、MIDI ファイルの読み書き、テンポトラックの操作、コードトラックの表示・非表示、テイクのクリップをそのまま並べるコピー、外部操作の命令。
- **時間の換算**: 拍・秒・小節の換算は `TempoMap` だけで行う。長さは場所によって変わるので、始まりと終わりを別々に換算する。オーディオのスレッドには `RealtimeSwap` で渡す。
- **伸縮した音**: `Recordings/Stretched` に、伸縮を終えてから正しい名前で置く。ファイル名は録音の名前と伸縮の内容から決まり、両 OS で同じになる。なければ開くときに作り直し、使っていないものは消す。
- **形式の版**: 途中の変更も、伸縮したクリップや伸縮から外したクリップもない曲は 8 のまま。ある曲は 9。新しい版で作ったファイルを開くときは、保存すると失われるものがあることを確認する。
- **伸縮中の画面**: 0.5 秒を超えると、進み具合と「キャンセル」を出す。その間も画面を動かすため、メッセージを自分で処理する（`juce::detail::dispatchNextMessageOnSystemQueue`）。JUCE の内部の関数なので、JUCE を更新するときに確かめる。伸縮中の外部操作は断る。
- **クリップのメニュー**: 「テンポに追従して伸縮する」のチェックは、選んだクリップが全部追従しているときだけ付く。Mac 版にある、混在を示す印と説明の吹き出しは、JUCE のメニューにないので付けない。
- **パスの区切り**: `ProjectState::resolvePath` は `juce::File::getSeparatorChar()` を使う。Windows での動作は変わらない（Mac の上で試験するため）。
- **テイクからトラックへのコピー**: クリップだけをコピーし、無音はコピーしない（2026-12-30、ユーザーの指示）。範囲の中にクリップがない所では、トラックの元のクリップがそのまま聞こえる。 Mac 版も `00671a2` から同じ。
- **ダイアログの既定のボタン**: Enter で押されるボタンを、全ダイアログで青くする（`Source/Views/MyDAWLookAndFeel.*`。ボタンごとに色を付けない）。JUCE の `AlertWindow` は左端のボタンにフォーカスを当て、Enter はフォーカスのあるボタンを押す。キャンセルを既定にする画面では、もう一方のボタンに `setExplicitFocusOrder (2)` を付ける。進み具合の画面の「キャンセル」はフォーカスを受けない（前の画面の Enter で止まらないように）。
- **テスト**: `tests/TempoMapTests.cpp` に、Mac 版のコードで計算した値を入れた。

## 24. 波形の編集と無音部の切り取りで決めたこと（2026-12-31、Mac 版 Update9・Update10 for V6.0 の移植）

Mac の上で実装した。変えたファイル、PC で行うこと、確認の一覧は `docs/HANDOVER_2026-12-31_WaveformEditing_jp.md`。

- **同じにしたもの**: クリップの下半分のドラッグでの範囲選択、自動で付くフェードの決まり、フェードの設定（プロジェクトの `fadeSettings`）、クロスフェードを 1 本の波形で描くこと、動かしている間の元の波形、最大の拡大率（51200 ピクセル／秒）、無音部の切り取りの計算と設定の範囲。
- **自動のフェード**: 規則は `AutomaticFades.*` に置き、`ProjectState::endClipEdit` で、編集の前後のクリップを比べて付ける。編集と同じ 1 回の取り消しに入る。すでにあるフェードは変えない。テンポの変更では付けない。
- **形式の版**: `fadeSettings` を加えたが、版は変えない。古い版は読み飛ばす（保存すると、設定だけが初期値に戻る）。
- **無音部の切り取り**: `SilenceStripping.*` が計算、`ProjectStateSilence.cpp` が操作、`SilenceStripWindow.*` が画面。モーダルにしない（開いたままスクロール、拡大・縮小、再生ができるように）。OK まではクリップを変えず、結果は描くだけ。ほかの編集や元に戻す操作では、何も変えずに閉じる。
- **大きな座標**: 最大の拡大率では、長い曲の座標が JUCE の描画で扱える範囲を超える。描く前に見える範囲に切り、残りは `Theme.h` の `drawable` で収める。新しく描くものを足すときも同じにする。
- **元からあったもの**: Ctrl＋マウスホイールの拡大・縮小は Windows 版にはすでにあった。

## 25. 6.1（クリップのピッチ変更とリピート再生）で決めたこと（2027-01-01、Mac 版 Update14〜19 for V6.0 の移植）

Windows 版では、25 と 26 をまとめて 6.2 として出す（2027-01-01、ユーザーの指示。6.1 は公開していない）。リリースノートは 6.2 と 6.1 に分け、6.1 の日付は 2026-12-31 とした（2027-01-02、ユーザーの指示）。

Mac の上で実装し、PC でビルドと確認をした。変えたファイル、結果、残りの確認は `docs/HANDOVER_2027-01-01_V6.1_jp.md`。ピッチ変更の仕様は Mac 版の `docs/CLIP_PITCH_PLAN_jp.md`。

- **同じにしたもの**: ピッチの変え方（リサンプリングと伸縮）、フォルマント、変換する範囲（使っている所の前後 5 秒まで）、変換した音のファイル名、つなぎ目のフェード、グループでの扱い、プロジェクトの形式、外部操作の命令、リピートの範囲と折り返しの決まり。
- **形式の版**: ピッチを変えたクリップがある曲は 10。なければ 8 か 9 のまま。リピートの ON／OFF は `punchRange.repeats` に書き、版は変えない（古い版は読み飛ばす）。
- **リピートの仕組み**: `transportFrame` は止まらずに進み、`TransportLoop` で曲の位置に直す。トラック、MIDI、オートメーション、クリック、プラグインに渡す位置、画面の再生位置が、同じフレームで折り返す。オーディオのスレッドには `RealtimeSwap` で渡す。
- **折り返しの音**: 範囲の終わりの 5 ms で、先頭の直前の音へクロスフェードする。先頭の音（拍の頭の打楽器など）はそのまま鳴る。MIDI は、クリップのノートを止め、ペダルなどを戻してから先頭を鳴らす。鍵盤で弾いている音は止めない。
- **再生中の変更**: 先読みした所に掛からなければ、止めずに切り替える。掛かるときは、`onRestartPlayback` でその位置から再生し直す。
- **Mac 版と違う所**: リピートのボタンの絵は、フォントの文字ではなく図形で描く。マスターのオートメーションは Windows では再生と同じ位置で読むので、変更時の余裕の計算からマスターの遅れを除いた。
- **テスト**: `tests/ClipPitchTests.cpp` に、Mac 版のファイル名などの値を入れた。`tests/MIDITests.cpp` に、折り返しの位置と MIDI の確認を足した。

## 26. 6.1（Melodyne での編集とスナップのボタンの点滅）で決めたこと（2027-01-01、Mac 版 Update3〜7 for V6.1 の移植）

Mac の上で実装し、PC でビルドと確認をして、4 か所を直した（Melodyne の画面での Ctrl+Z、最初の編集が 2 つの UNDO になる、ボタンを離した直後の読み取り、閉じた後に前に出るウィンドウ）。聞こえ方など、手での確認が一部残る。変えたファイル、PC で行うこと、確認の一覧は `docs/HANDOVER_2027-01-01_ARA_jp.md`。仕様は Mac 版の `docs/ARA_MELODYNE_PLAN_jp.md`。

- **同じにしたもの**: 方式（クリップの範囲の前後 5 秒までを `Recordings/ARA` に書いて再生する）、順序（録音 → ARA → ピッチ変更・テンポ）、編集データの形式、ファイル名、プラグインの ID、ライセンスの確認、使えない条件、見張りの時間と選択肢、点滅する操作。
- **形式の版**: ARA の編集があるクリップがある曲だけ 11。
- **つなぎ目のクロスフェード**（ユーザーの指示、Windows で先に実装）: 分割した片方の音程を変えると、隣のクリップをフェードの長さだけ延ばして重ね、上のクリップのフェードで交差させる。25 の「つなぎ目のフェード」（両側に付ける）に代わるもの。Mac 版も同じ方式に直した（2027-01-01）。
- **JUCE の ARA の機能は使わない**: `JUCE_PLUGINHOST_ARA` は ARA SDK の全体を必要とする。必要なヘッダー 2 つだけを `ThirdParty/ara` に置き、VST3 の `IPlugInEntryPoint2` を `ARAHost.cpp` から直接使う。
- **Mac 版と違う所**: プラグインは AU ではなく VST3。一覧に「Melodyne」という名前の VST3 があれば、メニューを出す。1 回の操作の区切りは、プラグインの画面のスレッドに届くマウスとキーのメッセージを数えて決める。応答しないときの表示は、別のスレッドの `TaskDialogIndirect`。
- **完全なソースの zip**: `scripts/make-source-zip.ps1` の許可リストに `ThirdParty/ara` を足した。6.0 で加えた `ThirdParty/signalsmith` も抜けていたので、一緒に足した。

## 27. 6.2（歌声音源のテンポ追従）で決めたこと（2027-01-01、Mac 版 6.2 の段階 1 の移植）

Mac の上で実装し、PC でビルドと確認をした。変えたファイル、結果は `docs/HANDOVER_2027-01-01_ARATempo_jp.md`。6.2 の残りの作業は `docs/HANDOVER_2027-01-01_Remaining_jp.md`。仕様は Mac 版の `docs/ARA_TEMPO_PLAN_jp.md`。

- **同じにしたもの**: 方式（ARA 版を画面も音も使わずに動かす）、送る時期、テンポ表の細かさ（1/4 拍ごと、1 区間 1024 点まで）、手入力のテンポを置き換えること。
- **Mac 版と違う所**: 楽器と ARA 版は、AU の番号ではなく VST3 のクラス ID で見分ける。
- **段階 2 と 3 の移植**（2027-01-01、Mac の上で実装し、PC で確認した）: 変えた直後の再生と書き出しは、テンポを先に送って、届くまで待ってから始める（再生は最長 2 秒。実時間の書き出しはさらに 2 秒）。ほかのアプリが ARA 版の接続口を使っているときは、開かずに知らせる（`ProcessUtils::isPortHeldByAnotherProcess`）。見張りは、ARA 版を開く、送る、閉じる間も働く。設定の文言は Mac 版と同じ。
- **音源の破棄**: 歌声音源は、使っているものが残っているうちは破棄しない。外したものは設定を新品の状態に戻して取っておき（`AudioEngine::parkInstrument`）、次のトラックで使う。使うものがなくなって 3 秒たったら破棄する。「作ってから 3 秒待つ」規則に代わるもの。Mac で動かすと、その規則でも毎回落ちた。種類は名前とクラス ID の両方で見分け（起動直後は名前で引けない）、新品の設定がないものは使い回さない。
- **接続口の番号**: プラグインの版で違う。2.0.4 は 40219、2.3.1 は 40221 から空いている番号。2.3.1 では、ほかのアプリと同時に使ってもテンポは混ざらない。40219 の判定は古い版のために残す。
- **製品名を書かない**（ユーザーの指示）: マニュアル、リリースノート、文書、ソースには歌声音源の製品名を書かず、「ARA を使用してテンポを同期するインストゥルメント」のように機能で説明する。
- **外した音源の片づけ**: 外した音源はすぐに音の処理から切り離す。歌声音源の破棄は、上の「音源の破棄」のとおり。エフェクトは、前のものを片づけてから次を読み込む。
- **書き出しの中止と終了**: 待つ間、プラグインのウィンドウのメッセージだけを処理する。MyDAW の操作は進めない。

## 28. 6.2 の追加分（MIDI の編集とコードの表示）で決めたこと（2027-01-02）

Mac 版と同じく、6.3 とせず 6.2 に含めて公開する（途中の引継書では 6.3 と呼んでいた）。Mac の上で実装し、単体テストと画面の操作の確認まで済ませた。PC でもビルドと確認を済ませた（残りは、跳ねを耳で聴く確認だけ）。変えたファイル、PC で行うこと、確認の一覧は `docs/HANDOVER_2027-01-02_V6.3_jp.md`。

- **同じにしたもの**: 点のコピーと貼り付け、クォンタイズの裏拍の遅れ（0・33・50% が直線・3 連符・付点）、ピアノロールの上のコードトラック、構成音以外の赤い表示、左の欄のスライダー、MIDI クリップの上半分で移動・下半分で範囲選択、`midi.quantize` の `swing`。
- **コードトラックの表示は 1 つの部品**: `Views/ChordLane` を両方の画面で使い、目盛りなどの違いは `Host` で渡す。
- **入れなかったもの**: 入出力の機器を変えたときに固まる不具合の修正。Mac の音の仕組みに固有の原因で、Windows 版のソースには当たる所がない。
- **Mac 版と違う所**: 2 つの音符のボタンの絵は、フォントの文字ではなくソースで描いている。
- **標準色は macOS 26 のもの**: `Theme.h` の赤、オレンジ、黄、水色、紫、青緑、アクセントの青。Mac 版は名前で色を指定しているので、macOS の版で色が変わる。今後もこの値に合わせる。

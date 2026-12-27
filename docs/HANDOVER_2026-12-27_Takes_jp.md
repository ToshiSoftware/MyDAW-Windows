# 引き継ぎ: テイク（Windows 版 5.2）

2026-12-27、Mac の上で Mac 版（Update4 for V5.1〜Update1 for V5.2、`2e2d9b9..67382c4`）に合わせて実装した。PC（MSVC）でのビルドとテストは 2026-12-27 に合格した。

仕様は Mac 版の `docs/TAKES_PLAN_jp.md`。

## PC で残っていること

1. ビルドとテスト（下の「ビルド」）。**2026-12-27 に PC で合格し、コミットした**。
2. 画面と録音の確認（下の「確認すること」）。外部操作で確かめたのは、TAKE の ON、TAKE 02 への録音（停止後に S が ON）、再生中の S の切り替え、範囲のコピーと UNDO／REDO、保存。マウスとキーの操作、パンチインとロールバック、MIDI はまだ。
3. マニュアルの PDF の作り直し。**2026-12-27 に済み**。4 の写真を撮り直したら、もう一度作る。
4. 図 3-3（トラックヘッダー、`track-header.png`・`track-header_jp.png`）などの画面写真には TAKE ボタンがない。Windows の画面で撮り直す。
5. 公開するとき: リリースノートの 5.2 の見出しを「最新版」にし、5.1 から外して日付を入れる。Mac 版の 5.2 もまだ公開していない。

## 何が変わったか

- **テイク**: オーディオトラックの TAKE を ON にすると（確認あり、OFF には戻せない、UNDO の履歴は消える）、TAKE 01 と 02 ができ、クリップは TAKE 01 へ移る。＋ で追加（99 まで）、✕ で削除（最後の 1 つは残る）、▼／▶ で表示を開閉する。R と S は 1 トラックに 1 つずつ。録音が終わると、録ったテイクの S が自動で ON になる。
- **トラックへコピー**: テイクの下半分のドラッグで範囲を選び、↑ か右クリックの「トラックへコピー」。上半分はふつうのクリップ編集で、ポインターは手のひら。
- **番号**: クリップの左上に、重なりの順（1 がいちばん下）と、コピー元のテイク（TAKE 01 など。幅に入らないときは出ない）が出る。「隠れているクリップを最上位にする」の一覧は `[2] ファイル名` の形。
- **MIDI クリップ**: 重なりの番号と、最上位にする操作を追加した。
- **Shift＋ドラッグ**: 時間の位置を変えずに上下へ移動。Alt と一緒ならコピー（オーディオ・MIDI とも）。
- **外部操作**: `take.list`、`enable`、`add`、`delete`、`set_record_arm`、`set_solo`、`copy_to_track`。`clip.*`・`range.*`・`analyze.clip` に `take`、`clip.move`・`duplicate` に `to_take`。
- **ファイル形式**: version 8。5.1 以前で開くと、テイクはミュートされたふつうのトラックに見える。保存しても、5.2 で開けばテイクに戻る。
- **チューナー**: 録音待機のテイクを選んで開くと、親のトラックの入力を使う。

## 変えたファイル

| ファイル | 内容 |
|---|---|
| `Source/Models/Takes.*`（新規） | テイクの規則（番号、R と S、読み込みと保存） |
| `Source/Models/ProjectStateTakes.cpp`（新規） | テイクの操作、トラックへのコピー |
| `Source/Models/ProjectDocument.*` | version 8 の項目 |
| `Source/Models/ProjectState*.cpp`・`.h`、`Audibility.cpp`、`ClipEditing.cpp`、`ClipLayering.*` | 録音先、並べ替え、複製、編集、MIDI の重なり順、番号 |
| `Source/Audio/TrackRenderer.*`、`AudioEngine.cpp` | S のテイクの再生、範囲の書き出し、録音ファイル名 |
| `Source/Views/TakeHeader.*`（新規）、`TrackHeader.*`、`ArrangerView.*`、`MixerView.cpp`、`MainDAWView.cpp` | 画面 |
| `Source/Control/TakeCommands.cpp`（新規）ほか `Source/Control/*` | 外部操作 |
| `tests/TakeTests.cpp`、`tests/fixtures/takes_v8.mydaw`（新規）、`ProjectDocumentRoundTrip.cpp` | テスト |
| `CMakeLists.txt` | バージョン 5.2、新しいファイル |
| `Resources/ja.lproj/*.strings` | `Localizable.strings` は Mac 版の写し。`Windows.strings` に 1 つ追加（Ctrl+Z の表記） |
| `ReleaseNotes_*.md`、`README*.md`、`CLAUDE.md`、`docs/PORTING_PLAN_jp.md`、`docs/manual/*.html`、`docs/manual/images/takes-*.svg` | 文書と図 |

## Mac での確認結果

Windows 版のソースを Mac（clang、JUCE 8.0.11）でビルドし、仮のオーディオデバイス（入力は正弦波）と擬似的なマウス操作で動かした。

- コンパイルはエラーなし。`tests/` のテストは合格（`takes: OK`）。文字列の訳の抜けはない。
- S を ON にしたテイクの書き出しは、テイクモードにする前のトラックの書き出しと 1 サンプルも違わない。ゲイン・フェード・重なりのある範囲をコピーした音も、元と一致した。
- 編集していない範囲のコピーは元のファイルを参照する。UNDO／REDO で戻り、進む。
- 下半分のドラッグは、別のトラックまで動かしても 1 つのテイクの範囲になる。クリックで解除される。ポインターの形も切り替わる。
- Shift＋Alt のドラッグは同じ時間にコピー、Shift だけなら移動。トラックへ移すと元のテイクの番号が付く。
- 録音は R のテイクに入り、録音中の波形もそこに出て、終わると S が ON になる。
- トラックの並べ替えと複製で、テイクも一緒に動く。
- Windows 版が保存したファイルを Mac 版の読み込みコードで開き、書き直して比べた。違いは、以前からある `rendersInRealTime` の書き方（Windows 版は false なら書かない）だけだった。

確認していないこと: MSVC でのビルド、Windows での表示（アイコン、文字の幅）、右クリックメニューとダイアログの操作、実際のオーディオインターフェイスでの録音、高い拡大率の画面での範囲の反転表示、MIDI の Shift＋ドラッグ。

## ビルド

```powershell
./scripts/build.ps1 -Test
./scripts/check-strings.ps1
./scripts/build.ps1 -Run
./scripts/make-manual.ps1
```

`-Test` の出力に `takes: OK` と `layering: OK` が出ること。

## 確認すること

1. クリップのあるオーディオトラックで TAKE を押し、「ON にする」を選ぶ。TAKE 01 と 02 ができ、クリップが TAKE 01 に移る。確認の文に「Ctrl+Z」と出る。
2. TAKE 02 の R を ON にして録音する。録音中の波形が TAKE 02 に出て、停止すると S が ON になり、すぐ再生できる。パンチインとロールバックでも同じ。
3. 再生しながら S を切り替える。音が切り替わり、再生は止まらない。
4. テイクの下半分をドラッグして範囲を選ぶ。範囲が反転表示になる（表示スケール 100 % と 150 % など、どちらでもぼやけない）。↑ と、右クリックの「トラックへコピー」の両方でコピーできる。
5. 上半分では手のひら、下半分では I の形のポインターになる。上半分でフェード・ゲイン・端の操作ができる。
6. クリップを Shift を押しながら、別のテイクやトラックへドラッグする。時間がずれない。Alt も押すとコピーになる。MIDI クリップでも同じ。
7. ▼ でテイクを隠すと S が OFF になる。テイクの下端をドラッグしていちばん低くしても、ボタンが使える。
8. MIDI クリップを重ねて右クリックし、「このクリップを最上位にする」と「隠れているクリップを最上位にする」を使う。
9. テイクのあるプロジェクトを保存して開き直す。R は戻り、S は OFF になっている。Mac 版 5.2 でも開ける。
10. Claude のチャットで「Vocal のテイク 1 の 2 小節目から 4 小節目までをトラックへコピーして」と頼む。

## 一緒に直した不具合

- トラックやフォルダーを複製すると、ボリュームオートメーションの線の曲がり（`curve`）が複製先で失われ、直線になっていた。Mac 版も同じ不具合で、両方を直した（`ProjectStateRows.cpp` の `makeTrackCopy`）。確認: 曲げた線のあるトラックを複製し、複製先でも曲がっていること。

## オートメーションの点の複数選択とコピー（2026-12-27 追加、Mac 版 `fbf69e9` = Update2 for V5.2）

- **選択**: クリックで 1 つ、Shift＋クリックで追加／解除、空いている所からのドラッグで囲む、Ctrl＋ドラッグの時間の範囲（クリップの上の点用、トラックだけ）。選んだ点は白。MASTER の行でも囲める。
- **移動**: 選んだ点を 1 つドラッグすると全部が同じだけ動く（別のトラックと MASTER も）。選んでいない点は追い越せない。-∞ の点は、それ自体をドラッグしない限り -∞ のまま。
- **削除**: Delete。クリップか時間の範囲も選ばれていればクリップ側だけが消える。右クリックの「選択した点をすべて削除」は点だけ。
- **コピー**: Ctrl+C／X／V と右クリックメニュー。再生位置に最初の点が来て、同じ時間にあった点は置き換わる。貼り付け先は選択中のトラック、MASTER の行を最後にクリックしていれば MASTER（名前が白く反転する）。貼り付け先の A が OFF なら何もしない。
- 変えたファイル: `Source/Models/VolumeAutomation.*`、`ProjectState.{h,cpp}`、`ProjectStateMixer.cpp`（選択・移動・コピーの本体）、`ProjectStateEditing.cpp`、`Source/Views/VolumeAutomationLane.*`、`ArrangerView.cpp`、`MainDAWView.cpp`、`Resources/ja.lproj/Localizable.strings`、`tests/MixingTests.cpp`、マニュアルの HTML、リリースノート、README。
- Mac の上の確認用ビルドでは、モデルのテストと、マウス操作を模したテスト（選択、囲み、移動、UNDO、削除、別トラックと MASTER への貼り付け、A が OFF、クリップとの切り替え）が通った。

PC で確認すること:

1. 上の操作を実際のマウスとキーで一通り（特に Ctrl+C／X／V と Delete、右クリックメニュー）。
2. クリップのあるトラックで、Ctrl＋ドラッグの範囲から点だけを右クリックでコピーできること。
3. 再生中に点をまとめて動かしても音が途切れないこと。

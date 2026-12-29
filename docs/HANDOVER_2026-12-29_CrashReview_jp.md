# 引き継ぎ: Windows 版で直すこと（極端な値とプラグインの例外への備え）

2026-12-29、Mac 版のソースを、異常終了と例外処理を中心に総点検して直した（Mac 版 5.4.20261228.2355。まだコミットしていない）。見つかった問題が Windows 版にもあるかを、総点検（`e7af90b`）のあとのソースで調べ、**直すもの**をここにまとめる。

Windows 版はソースを読んで調べた。MyDAW for Windows を動かして確かめてはいない。項目 1 のループだけは、計算の部分を抜き出して Mac の上で試した。Windows 版のソースには何も変更を加えていない。行番号は調べた時点のもの。

## まとめ

| | 問題 | Windows 版の場所 | 優先 |
|---|---|---|---|
| 1 | 極端に遠い位置へ移動すると、画面の描画が終わらず固まる | `Control/ControlReferences.cpp` 44、65 行、`Audio/AudioEngine.cpp` 1076 行、`Views/ArrangerView.cpp` 77 行 | 高 |
| 2 | テイクの極端に長い範囲をコピーすると、固まったままディスクがいっぱいになるまで書く | `Audio/TrackRenderer.cpp` 234 行 | 高 |
| 3 | プラグインが投げた C++ の例外を受け止めない | `Audio/PluginHost.cpp`、`Audio/InstrumentHost.cpp`、`Views/PluginWindow.cpp` 22 行 | 中 |
| 4 | プロジェクトを開くとき、上限のない値がある | `Models/ProjectDocument.cpp` 104、311、470〜478、492 行 | 低 |
| 5 | 外部操作の数値に無限大が入る | `Control/ControlProtocol.cpp` の `Params::number` | 低 |

1 と 2 は、おもに外部操作（AI）が桁を間違えたときに起きる。ふつうの画面操作では、まず起きない。

Mac 版（Swift）は、大きすぎる小数を整数に変えるとその場で異常終了した。C++ では落ちずに、でたらめな値（x64 では `INT_MIN` など）になって先へ進む。そのため Windows 版では、異常終了ではなく「固まる」「おかしな位置になる」という形で出る。

## 直すこと

### 1. 位置に上限を付ける

`Units::secondsFrom` は、負の値と無限大は断るが、上限がない。`setCurrentTime` にもない。オートスクロールが ON なら、`transport.locate` は `revealPlayhead` で表示もそこへ動かす。

ルーラーの描画（`ArrangerView.cpp` 77〜87 行）は、最初の目盛りの番号を `int` にしている。番号が `int` に入らないと、目盛りが画面の右端に届くことがなく、`for (;; ++marker)` が終わらない。メインスレッドなので MyDAW は操作を受け付けなくなり、保存していない変更は失われる。

抜き出したループの結果（120 BPM、拍の表示、50 px/秒）:

| 位置 | ルーラー | グリッド（525 行） | コードの小節線（`ChordLane.cpp` 111 行） |
|---|---|---|---|
| 1e8 秒、1e9 秒 | 終わる | 終わる | 終わる |
| 1.1e9 秒〜1e15 秒 | **終わらない** | 終わる | 終わる |
| 1e17 秒 | **終わらない** | **終わらない** | **終わらない** |

「999999999:1:1」（4/4、120 BPM で約 2e9 秒）のような位置でも起きる。クリップを遠くへ動かしたり読み込んだりしたあと、そこまでスクロールしたときも同じはず。

直し方:

- `Units::secondsFrom` の最後で、`ProjectFileLimits::maximumSeconds`（1e8 秒）を超える位置を `ControlError::invalid (field, "a position within the project's length limit")` で断る。位置を受け取る命令はすべてここを通るので、これでクリップの移動、読み込み、範囲、テンポに合わせた MIDI の位置もまとめて守れる。
- `Units::ticksOfBBT` で、小節の番号を 1〜1,000,000,000 に限る。いまは `(*bar - 1) * ticksPerBar` が 64 ビットからあふれうる。桁の多すぎる数字は `getLargeIntValue` があふれるので、桁数も見る。
- `AudioEngine::setCurrentTime` と `ProjectState::setTimelineScrollTime` でも、有限でない値は 0 に、大きい値は `maximumSeconds` に収める（`ProjectFileLimits::seconds` が使える）。
- 1e8 秒なら、最も速い 400 BPM でも拍の番号は約 6.7 億で `int` に入る。描画のループは直さなくてよい。
- Mac 版: `ControlReferences.swift` の `seconds(from:)` と `maximumBar`、`AudioEngineManager.swift` の `currentTime`。

### 2. 1 つのファイルに書く長さに上限を付ける

`TrackPlaybackPlan::write` は、渡された範囲を最後まで書く。`take.copy_to_track` の `end` を大きくすると、音のない部分も無音で書き続ける。JUCE の WAV は 4 GB を超えても RF64 として書けるので止まらない。1e8 秒なら約 38 TB になる。メインスレッドで書くので、その間は操作できず、取り消しもできない。ディスクがいっぱいになれば失敗として止まり、途中のファイルは消える。

Mac 版では、同じ命令の試験中に実際に 33 GB を書いた。**1 の上限だけでは防げない。**

直し方:

- `write` の先頭（ファイルを作る前）で、32 ビット × チャンネル数の大きさを計算し、4 GB（ヘッダーの分として 65,536 バイトを引く）を超えるなら `juce::Result::fail` で、下の文言を返す。
- 48 kHz のステレオで約 3 時間 6 分、モノラルで約 6 時間 12 分まで書ける。
- 画面からの「トラックへコピー」と、グループのクリップをそろえる処理も `makeClip` から同じ関数を通るので、一緒に守れる。
- Mac 版: `TrackRenderer.swift` の `write(from:to:…)`。

文言（Mac 版の `Localizable.strings` にあるものと同じ）:

| 英語 | 日本語 |
|---|---|
| The range is too long for one audio file (4 GB). | 範囲が長すぎて、1つのオーディオファイル（4 GBまで）に収まりません。 |

### 3. プラグインの例外を受け止める

プラグインを呼ぶところに `try` がない。プラグインが C++ の例外を投げると MyDAW ごと終わる。保存中（`captureState`）に起きれば、保存もできない。

受け止める場所（すべてメインスレッド）と、失敗したときの扱い:

| 呼び出し | 失敗したとき |
|---|---|
| `PluginHost::create`、`createInstrument`（読み込みから `prepare` まで） | `error` に理由を入れて `nullptr`。使えないプラグインとして扱われ、保存した設定も残る |
| `PluginSlot::captureState`、`InstrumentSlot::captureState` | `std::nullopt`。`ProjectState::capturePluginStates` が、ファイルにあった設定を残す |
| `restoreState` | `false` |
| `setOffline`、`prepare` | 記録して続ける |
| `PluginWindow.cpp` の `createEditor` | 汎用の画面にする |
| `PluginCommands.cpp` 740 行の `setCurrentProgram` | `ControlError (internalError, …)` |

- `catch (const std::exception&)` と `catch (...)` の両方が要る。`CommandRegistry` が受け止めるのは `std::exception` だけなので、ここにも `catch (...)` を足しておくとよい。
- 小さな関数を 1 つ作り、失敗したときの値と処理を渡す形にすると、同じ書き方をくり返さずに済む（Mac 版: `VST3Host/VST3PluginInstance.cpp` の `guarded`）。
- `processBlock`（オーディオスレッド）は、Mac 版でも対象にしていない。
- 不正なメモリの読み書き（アクセス違反）は `try` では受け止められない。防げるのは C++ の例外だけ。

### 4. プロジェクトを開くときの上限をそろえる

クリップの位置と長さ、再生位置は `ProjectFileLimits::seconds` で守られている。次の値には上限がない。Windows 版で落ちる使い方は見つからなかったが、Mac 版は修正前、パンチの範囲、コード、入力チャンネルの値で異常終了した。同じファイルを両方で開くので、そろえておく。

| 値 | 上限 |
|---|---|
| `punchRange` の `startBeat`、`endBeat` | 0〜1e8 拍、有限 |
| `songRange` の `startBeat`、`endBeat` | 同上（ないときは、ないまま） |
| `chordTrack` の `startBeat`、`lengthBeats` | 同上（`normalized` の前に） |
| ボリュームオートメーションの `time` | 0〜1e8 秒、有限 |
| `inputChannelIndex` | 0〜1023 |

### 5. 無限大を数値として受け取らない

文字列の数値は有限かどうかを見ているが、JSON の数値（`1e999` など）は見ていない。いまの命令は、それぞれの範囲の確認で止まるので、実害は見つからなかった。`Params::number` で有限でない値を断れば、これから足す命令も守れる。

## 直さなくてよいもの

- **プラグインの設定の保存**: Mac 版では、読み込みの途中に保存すると設定が初期値に戻った。Windows 版は、読み込んだその場で設定を戻し、読み込めないプラグインの設定はファイルのものを残す。
- **読み込みを待たない書き出し**: 同じ理由で、Windows 版では起きない。
- **AI チャットの相手が終わったときの書き込み**: Windows では `WriteFile` が失敗を返すだけで、MyDAW は終わらない。
- **止まったプラグインの検査**: 60 秒で強制終了している。
- **クリップ、トラック、ノートなどの番号**: 使う前に範囲を確かめている。
- **深い入れ子の JSON**: `isNestedTooDeeply` で断っている。
- **ピアノロールの下の欄の高さ**: 40 より小さくならないので、0 で割ることはない。
- **書き出しの長さ**: `export.mix` は `maximumSeconds` まで。進み具合が出て、取り消せる。

## 直したあとの確認

**使い捨てのプロジェクトで行う。** 2 は、直っていないとディスクがいっぱいになるので、タスクマネージャーからすぐ終了できるようにして、空き容量も見ておく。

1. オートスクロールを ON にし、外部操作で `transport.locate` に `{"sec": 1e12}`、`{"sec": 1e300}`、`"999999999:1:1"`、`"99999999999999999999:1:1"` を送る。どれもエラーが返り、画面は固まらない。`{"sec": 1e8}` は通り、ルーラーが表示される。
2. `clip.move`、`clip.import_audio`、`midi.add_notes`、`automation.add_points` にも同じ位置を送る。
3. テイクのあるトラックで、`take.copy_to_track` の `end` に `{"sec": 90000000}` を送る。すぐに文言が返り、`Recordings` に新しいファイルが残らない。数秒の範囲は、これまでどおりコピーできる。
4. `.mydaw` を写し、項目 4 の値を `1e300`、`-1e300`、`1e999` などに変えて開く。落ちず、保存して開き直せる。
5. 例外を投げるだけの試験用 VST3 があれば、読み込み、画面、保存で試す。なければ、`captureState` に一時的に `throw` を入れて、保存できることを確かめる。
6. ふだんのプロジェクトで、プラグインの読み込み、設定の保存と復元、画面、テイクのコピー、書き出しがこれまでどおり使える。

Mac 版では、すべての命令に異常な値を送る試験（14,172 回）、壊したプロジェクト（1,032 個）、壊した MIDI ファイル（20 万個）で異常終了がないことを確かめた。Windows 版でも、1〜4 をまとめて送る小さなスクリプトを作ると、あとの版でもくり返せる。

## 終わったら

- `ReleaseNotes_{jp,en}.md` に、使う人に分かる言葉で書く。例: 「AI が極端に遠い位置を指定すると、MyDAW が固まることがあったのを直しました。」
- `docs/PORTING_PLAN_jp.md` §20 の「異常終了と書き込みの失敗」に、決めたことを足す。

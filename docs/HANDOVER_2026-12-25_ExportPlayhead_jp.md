# 引き継ぎ: AI の書き出し中のカーソルと自動スクロール（Windows 版）

2026-12-25、Mac の上で書いた。Windows 版のソースはまだ変更していない。PC で再現を確かめ、下の修正案を入れてテストする。

## 結論

| | Mac 版（修正前） | Windows 版（5.0） |
|---|---|---|
| AI の書き出し中にカーソルが動く | 動かない | **動く** |
| 1 回目の書き出しを画面が追いかける | 追いかけない | **追いかける** |
| 表示より左から始まる再生・書き出し（2 回目以降の測定など） | カーソルが画面の外 | **カーソルが画面の外（直す）** |
| 書き出しのあと、表示が元の位置に戻る | もともと動かない | **戻らない（直す）** |
| 書き出し中にスペースキーやルーラーで止める | 途中から無音などのファイルが成功扱いになるおそれ | **何も起きず、止められない（直す）** |

Mac 版と同じ原因の不具合はないが、AI に MIX を頼むと、2 回目の測定からカーソルが見えなくなる。利用者には Mac 版と同じ症状に見える。

これはソースを読んだ結果で、Windows 版を動かして確かめたものではない。

## 背景

AI は音量のバランスを見るとき、`transport.play` ではなく `export.mix`（マスターの書き出し、実時間）を何度も使い、できたファイルを `analyze.file` で測る。利用者には「AI が再生している」ように聞こえる。

Mac 版は書き出しのときにカーソルのタイマーを動かしていなかった。Windows 版は `AudioEngine::startExport` が通常の再生と同じ `start()` を呼び、`currentTime()` は `renderedFrame` から計算するので、カーソルは動く。`ArrangerView::timerCallback` も `isPlaying()` を見て `followPlayhead()` を呼ぶ。

## Windows 版に残っている原因

1. **自動スクロールが前にしか進まない。** `ArrangerView::followPlayhead()` は、カーソルが表示の右端の 90 % を過ぎたときだけスクロールする。開始位置が表示より左にあると、カーソルが追いつくまで何もしない。
2. **書き出しのあと、カーソルだけが戻る。** `AudioEngine::finishExport()` はカーソルを元の位置（`exportPreviousTime`）に戻すが、スクロール位置はそのまま。1 回目の書き出しで表示が曲の終わりまで進み、2 回目は 1 の状態で始まる。
3. **止められない。** `ProjectState::toggleTransport`、`stopTransport`、`seek`、`rewindToSongStart` は、`isExporting()` のあいだ何もしない。ファイルメニューの書き出しならダイアログのキャンセルがあるが、`export.mix` ではダイアログが出ないので、利用者が止める方法がない。

計算式だけを取り出した計算（表示幅 15 秒、60 秒の書き出しを 3 回）では、カーソルが画面にある時間は 1 回目 100 %、2 回目と 3 回目は 20 % だった。修正案ではどれも 100 %。

`transport.play` の `from` と `transport.locate` も、原因 1 は同じ。

## 直したあとの動作（Mac 版と同じ）

- 自動スクロールが ON で、開始位置が画面の外にあるときは、そこを表示してから始める。書き出し、`transport.play`、`transport.locate` のどれも。
- 書き出しが終わったら（キャンセルでも）、カーソルも表示も元の位置に戻る。
- 自動スクロールが OFF のときは、表示を動かさない。
- `export.mix` の途中で利用者が次の操作をしたら、書き出しを中止し、ファイルを残さない。`export.status` の `error` は `The export ended early: playback was stopped or moved in MyDAW.`
  - 再生／停止、録音ボタン（スペース、R）: その位置で止まる。
  - Rewind: 開始フラグへ戻って止まる。
  - ルーラーのクリック: その位置から通常の再生を続ける。
- ファイルメニューの書き出しは、止める方法を変えない（ダイアログのキャンセル）。
- 形式の変換中（取り込みが終わったあと）は音が出ていないので、再生などの操作をしても書き出しは中止しない。

Mac 版の対応するコード: `ProjectState.captureMasterMix`、`ProjectState.revealPlayhead`、`AudioEngineManager.exportMasterMix`（`MasterExportInterrupted`）。

## 修正案

Mac で、GitHub の main（2026-12-23）と同じ内容のソースに当て、変更した 3 つの `.cpp` が JUCE 8.0.11 で構文チェック（clang）を通ることを確かめた。MSVC でのビルドと実行はしていない。

```diff
diff --git a/Source/Control/TransportCommands.cpp b/Source/Control/TransportCommands.cpp
index 2de60f4..27d1982 100644
--- a/Source/Control/TransportCommands.cpp
+++ b/Source/Control/TransportCommands.cpp
@@ -167,6 +167,7 @@ void registerTransportCommands (CommandRegistry& registry)
                         StopWatch::instance().cancel();
                         if (from)
                             state.seek (*from);
+                        state.revealPlayhead (from.value_or (engine.currentTime()));
                         if (! engine.isPlaying())
                         {
                             state.toggleTransport (false);
@@ -208,6 +209,7 @@ void registerTransportCommands (CommandRegistry& registry)
                         else
                             target = Units::position (c.params, "to", state).value_or (0.0);
                         state.seek (target);
+                        state.revealPlayhead (target);
                         return StateSerializer::transport (state);
                     } });
 }
diff --git a/Source/Models/ProjectState.cpp b/Source/Models/ProjectState.cpp
index a009485..e12a3e9 100644
--- a/Source/Models/ProjectState.cpp
+++ b/Source/Models/ProjectState.cpp
@@ -494,7 +494,10 @@ void ProjectState::toggleTransport (bool recordArmedTracks)
 {
     auto& e = *audioEngine;
     if (e.isExporting())
-        return;   // the export dialog stops it
+    {
+        interruptControlExport();   // from the File menu, the dialog stops it
+        return;
+    }
     if (e.isPlaying())
     {
         stopTransport();
@@ -530,7 +533,10 @@ void ProjectState::toggleTransport (bool recordArmedTracks)
 void ProjectState::stopTransport()
 {
     if (audioEngine->isExporting())
+    {
+        interruptControlExport();
         return;
+    }
     audioEngine->stop();
     doc.currentTime = audioEngine->currentTime();
     sendChangeMessage();
@@ -539,12 +545,13 @@ void ProjectState::stopTransport()
 void ProjectState::seek (double time)
 {
     auto& e = *audioEngine;
-    if (e.isExporting())
+    const bool wasExporting = e.isExporting();
+    if (wasExporting && ! interruptControlExport())
         return;
-    const bool wasPlaying = e.isPlaying();
+    const bool wasPlaying = wasExporting || e.isPlaying();
     // Playback goes on as playback; only a record pass goes on recording.
     const bool wasRecordPass = e.isRecordPass();
-    if (wasPlaying)
+    if (e.isPlaying())
         e.stop();
     e.setCurrentTime (time);
     doc.currentTime = e.currentTime();
@@ -557,7 +564,7 @@ void ProjectState::seek (double time)
 void ProjectState::rewindToSongStart()
 {
     auto& e = *audioEngine;
-    if (e.isExporting())
+    if (e.isExporting() && ! interruptControlExport())
         return;
     const auto start = songStartTime();
     const double target = start.has_value() && e.currentTime() > *start + 0.001 ? *start : 0.0;
@@ -970,6 +977,15 @@ void ProjectState::setTimelineScrollTime (double time)
     sendChangeMessage();
 }
 
+void ProjectState::revealPlayhead (double time)
+{
+    if (! autoScrollEnabled() || timelineViewportWidth <= 1.0)
+        return;
+    const double visible = timelineViewportWidth / std::max (0.001, doc.pixelsPerSecond);
+    if (time < doc.timelineScrollTime || time >= doc.timelineScrollTime + visible * 0.9)
+        setTimelineScrollTime (std::max (0.0, time - visible * 0.1));
+}
+
 bool ProjectState::snapToGrid() const
 {
     return AppSettings::get().properties().getBoolValue (AppSettings::snapToGridKey, true);
diff --git a/Source/Models/ProjectState.h b/Source/Models/ProjectState.h
index 3bf842a..ebe153d 100644
--- a/Source/Models/ProjectState.h
+++ b/Source/Models/ProjectState.h
@@ -111,6 +111,9 @@ public:
     void seek (double time);
     /** To the song start flag, or to 0 when already on it, before it or without one. */
     void rewindToSongStart();
+    /** With auto-scroll on, scrolls to `time` when it is off screen: playing on
+        only scrolls forward, so a start left of the view stayed unseen. */
+    void revealPlayhead (double time);
     double currentTime() const;
 
     /** One quarter note in seconds at the project tempo. */
@@ -791,6 +794,10 @@ private:
     std::unique_ptr<juce::Timer> exportTimer;
     std::unique_ptr<juce::Thread> exportConversion;   // the conversion of the capture
     std::atomic<double> conversionProgress { 0.0 };
+    double exportScrollTime = 0.0;      // the view before the export
+    bool exportFromControl = false;     // started by export.mix: no dialog is open
+    bool interruptControlExport();
+    void restoreViewAfterExport();
     void shutDownMasterExport();
     void startMasterExport (double start, double end, const juce::File& destination);
     void pollMasterExport();
diff --git a/Source/Models/ProjectStateExport.cpp b/Source/Models/ProjectStateExport.cpp
index b12612a..3a8a0da 100644
--- a/Source/Models/ProjectStateExport.cpp
+++ b/Source/Models/ProjectStateExport.cpp
@@ -240,6 +240,7 @@ juce::String ProjectState::controlExportMasterMix (double start, double end, con
     if (destination.getParentDirectory() != masterExportFolder())
         exportFolderOverride = destination.getParentDirectory();
     startMasterExport (start, end, destination);
+    exportFromControl = exportState.exporting;
     return exportState.exporting ? juce::String() : exportState.error;
 }
 
@@ -295,9 +296,35 @@ void ProjectState::startMasterExport (double start, double end, const juce::File
     exportDeadlineMs = juce::Time::getMillisecondCounterHiRes() + ((end - start) + audioEngine->masterPluginLatency() + 4.0) * 1000.0;
     exportTimer = std::make_unique<ExportTimer> ([this] { pollMasterExport(); });
     exportTimer->startTimerHz (20);
+    exportScrollTime = doc.timelineScrollTime;
+    revealPlayhead (start);
     masterExportChanged();
 }
 
+/** The playhead is back where it was after an export; so is the view. */
+void ProjectState::restoreViewAfterExport()
+{
+    if (autoScrollEnabled())
+        setTimelineScrollTime (exportScrollTime);
+}
+
+/** The user stopped or moved the transport while export.mix ran: the export
+    ends without a file, and the playhead stays where it was heard. False when
+    no such export is being captured. */
+bool ProjectState::interruptControlExport()
+{
+    if (! exportFromControl || ! exportState.exporting || exportState.converting)
+        return false;
+    const double now = currentTime();
+    audioEngine->finishExport();
+    exportCapture.deleteFile();
+    audioEngine->setCurrentTime (now);
+    doc.currentTime = now;
+    sendChangeMessage();
+    finishMasterExport (false, "The export ended early: playback was stopped or moved in MyDAW.", false);
+    return true;
+}
+
 void ProjectState::pollMasterExport()
 {
     if (! exportState.exporting)
@@ -318,6 +345,7 @@ void ProjectState::pollMasterExport()
     }
 
     const bool captured = audioEngine->finishExport();
+    restoreViewAfterExport();
     sendChangeMessage();
     if (! captured)
     {
@@ -347,6 +375,7 @@ void ProjectState::pollMasterExport()
 void ProjectState::finishMasterExport (bool ok, const juce::String& error, bool cancelled)
 {
     exportTimer.reset();
+    exportFromControl = false;
     // A partly written file is not kept.
     if (! ok && exportState.converting)
         exportDestination.deleteFile();
@@ -370,6 +399,7 @@ void ProjectState::cancelMasterExport()
         return;
     }
     audioEngine->finishExport();
+    restoreViewAfterExport();
     exportCapture.deleteFile();
     sendChangeMessage();
     finishMasterExport (false, {}, true);
```

入れるときの注意:

- `finishMasterExport` は `exportTimer` を消す。`interruptControlExport` はタイマーの中から呼ばれないので問題ない。
- エラーの文は AI だけが読むので、`tr()` を通していない。次にダイアログを開くと `beginMasterExportDialog` が消す。

## PC での確認

先に**修正前の 5.0** で手順 1 と 2 を行い、症状が出ることを確かめる。

準備: 1 分以上の曲のコピーを開き、曲の一部だけが見える倍率にする。自動スクロールを ON、外部操作を ON にする。以下の `<…>` は PC に合わせて書き換える。

```powershell
$m = "<ビルドフォルダ>\mydaw-mcp.exe"
& $m call export.mix '{\"path\":\"C:/<一時フォルダ>/t1.wav\",\"start\":\"1:1:0\",\"end\":\"17:1:0\",\"overwrite\":true}'
& $m call export.status
```

（PowerShell 5.1 では JSON の `"` を `\"` と書く）

1. カーソルを曲の先頭に置いて書き出す。カーソルが動き、右端で画面が進むこと。終わったら、カーソルと表示が元の位置に戻ること。
2. 続けてもう一度書き出す。**最初からカーソルが見えること。**
3. カーソルと表示を曲の後ろのほうに置いて、先頭から書き出す。先頭が表示され、終わると後ろの位置に戻ること。
4. 自動スクロールを OFF にして 3 を行う。表示が動かないこと。
5. 書き出し中に、スペース、R、Rewind、ルーラーのクリックをそれぞれ試す。上の「直したあとの動作」のとおりになり、`export.status` に `error` が出て、ファイルが残らないこと。
6. 5 のあと、通常の再生と `export.mix` がもう一度できること。できたファイルを `analyze.file` で測り、長さが範囲どおりで、途中に無音がないこと。
7. 終了フラグより先まで書き出す。フラグで止まらないこと。
8. `transport.play` の `from` と `transport.locate` に、画面の外の位置を指定する。その位置が表示されること。
9. `export.cancel` で中止する。表示が元に戻り、`error` が `Cancelled.` のままであること。
10. ファイルメニューから書き出す。書き出しとキャンセルがこれまでどおりできること。終わると表示が元に戻ること。
11. チャットから「各トラックの音量を測ってバランスを取って」と頼み、測定のたびにカーソルが見えること。
12. `./scripts/build.ps1 -Test`、`./scripts/check-strings.ps1`、`./scripts/check-public.ps1` が通ること。

## 直したあとの文書

- `ReleaseNotes_jp.md` と `ReleaseNotes_en.md`。文案:
  - AI が音量の測定などのために曲を書き出しているあいだ、2 回目からカーソルが画面の外に出たままになることがあったのを直しました。開始位置が画面に表示され、終わるとカーソルと表示が元の位置に戻ります。AI の書き出しは、再生を止めたりカーソルを動かしたりすると中止できます。
  - Fixed: while the AI exported the song repeatedly, for example to measure levels, the playhead could stay off screen from the second time on. The start now comes into view, and afterwards the playhead and the view return to where they were. Stopping playback or moving the playhead now cancels an export started by the AI.
- `docs/PORTING_PLAN_jp.md` §17 に、直した内容を 1 行追加する。
- この引継書に、PC での結果を書き足す。

## PC での結果（2026-12-26）

修正案はそのまま当たった（`git apply`、ずれなし）。`./scripts/build.ps1 -Test` は通った（3 ファイル、mixing / plug-ins / MIDI / Export OK）。変更した `ProjectState.h` を読むファイルが再コンパイルされ、前からある警告が 2 つ出た（`AnalyzeViewCommands.cpp` の C4310、`ProjectStateEditing.cpp` の C4390。どちらも動作に影響なし、今回は触っていない）。

確認には、70 秒のサイン波 1 本の試験用プロジェクトを使った（表示倍率 70、表示幅は約 15 秒）。オーディオインターフェイスがつながっていなかったため、出力はモニターのスピーカー（WASAPI）にした。

| 手順 | 結果 |
|---|---|
| 1 | OK。カーソルが動き、右端で画面が進む。終わるとカーソルも表示も 1 小節目に戻る。 |
| 2 | OK。2 回目も最初からカーソルが見える。 |
| 3 | OK。30 小節目にいる状態で先頭から書き出すと先頭が表示され、終わると 30 小節目に戻る。 |
| 4 | OK。自動スクロール OFF では表示が 30 小節目のまま動かない。 |
| 5 | スペースと R は OK（その位置で止まり、`error` が上の文、ファイルなし）。Rewind とルーラーは**未確認**（下記）。 |
| 6 | スペース・R で中止したあとの `export.mix` は成功した。`analyze.file` での測定は未実施。 |
| 8 | `transport.locate` で画面の外（30 小節目）を指定すると表示された。`transport.play` の `from` は未確認。 |
| 7、9〜11 | 未確認。 |
| 12 | OK（`build.ps1 -Test`、`check-strings`、`check-public`）。 |

Rewind の試験中に、モニターの音声出力が Windows から消えた（オーディオのエンドポイントがすべて「Unknown」になり、戻らなかった）。そのため、書き出しはクリックの前に「範囲をすべて取り込む前に終了」で終わっていた。これは機器の問題で、修正とは関係がない。続きは、オーディオインターフェイスをつないでから行う。

試験で気づいたこと:

- 起動時の警告（例: オーディオ機器をプロジェクトのサンプルレートに設定できなかった）が出ていると、メインウインドウへのキー入力とクリックはすべてその警告に取られる。外部操作は通るので、AI から見ると「スペースを押しても止まらない」ように見える。仕様どおり。

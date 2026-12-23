# 引継書: アップデートの確認とリリースノート（2026-12-19、Mac から編集）

Mac 版（MyDAW 4.1、`Update4 for V4.1`、リリース v4.1.20261219.1116）に加えた「アップデートを確認」を、Windows 版にも移した。Mac 上で編集したため、**Windows 版はビルドも動作確認もコミットもしていない**。PC で次の「確認すること」を行い、問題がなければコミットしてリリースする。

**更新（2026-12-19、PC）**: 1 回目（ダイアログで知らせる版）はすべて完了。確認の 1〜8 は問題なし。マニュアル PDF を作り直してコミット・プッシュし、v4.1.20261219.1210 をリリースした。古いリリース v4.1.20261218.2156 は、ユーザーの指示で消した（タグは v4.0.0・v4.0.2 と同じく残してある）。詳しくは「PC での確認結果」。

**更新 2（2026-12-19、PC）**: そのあと Mac で、起動時の案内をモーダルのダイアログから、メインウインドウに重ねる枠（`UpdateNotice`）に変えた。PC でビルド・テスト・訳の照合は通った。リリースノートに一言足し、コミット・プッシュして v4.1.20261219.1252 をリリースした。画面での確認（3・7・8）もユーザーが行い、問題なし。前のリリース v4.1.20261219.1210 はユーザーの指示で消した（タグは残してある）。**すべて完了**。詳しくは「PC での確認結果（2 回目）」。

編集を始める前に、手元のファイルを GitHub の main と比べた。違いは `scripts/build.ps1`・`check-public.ps1` の改行コードだけで、コミットしていない変更はなかった。この引継書はコミットしない（Mac 版の引継書と同じ扱い）。

## 何をする機能か（Mac 版と同じ動き）

- **ヘルプ → アップデートを確認…**（「MyDAW ヘルプ」の下）: GitHub の API `https://api.github.com/repos/ToshiSoftware/MyDAW-Windows/releases/latest` から最新リリースの `tag_name`（例 `v4.1.20261218.2156`）を取り、`AppInfo::version` と比べる。
  - 新しいバージョンがあるとき: 「新しいバージョンの MyDAW があります。」に、最新と使用中のバージョン、Setup.exe で入れ替える案内、**ダウンロードページを開く**／**リリースノート**／**あとで** のボタン。
  - 「ダウンロードページを開く」は、そのリリースのページ（`html_url`）をブラウザで開く。
  - 「リリースノート」は、GUI の言語に合わせて `ReleaseNotes_jp.md` か `ReleaseNotes_en.md`（GitHub の main）を開き、**案内を出し直す**。読んだあとでダウンロードページも開けるようにするため。
  - 最新のとき: 「最新のバージョンを使用しています。」
  - 取得できないとき: 「アップデートを確認できませんでした。」と理由。**OK**／**リリースのページを開く**。
- **起動時の自動確認**: メインウインドウを出した約 5 秒後に、前回の確認から 24 時間たっていれば確認する。**知らせるのは新しいバージョンがあるときだけ**（最新のときや失敗したときは何も出さない）。失敗したときは確認した記録を残さないので、次の起動でまた確認する。
  - **起動時の案内はダイアログではなく、メインウインドウの上部中央に重ねて出す枠（`UpdateNotice`）**。モーダルではないので、出ている間も MyDAW の操作と終了ができる。ボタンは同じ 3 つで、「ダウンロードページを開く」と「あとで」で閉じ、「リリースノート」では閉じない。ウインドウの大きさを変えると中央に置き直す。
  - **MyDAW がいちばん手前のアプリ（`juce::Process::isForegroundProcess()`）で、ダイアログ（モーダル）が出ていないときだけ出す**。それ以外のときは 2 秒ごとに待つ。
  - こうしたのは、Mac 版で、ほかのアプリの後ろに出た起動時の案内（アプリ全体のモーダル）が見えないまま MyDAW のすべての操作と終了を止めたため（2026-12-19。Mac 版はメインウインドウのシートに変えた）。Windows でも JUCE のモーダルの間はメインウインドウを閉じられない。
  - メニューから確認したときは、今までどおりダイアログで出す（自分で選んだ直後で、MyDAW が手前にあるため）。
- **バージョンの比べ方**: `<リリース>.<YYYYMMDD>.<HHMM>` の形として、リリースの部分（4.1、4.0.2 など。足りない桁は 0）を数値で比べ、同じならビルド日時を比べる。先頭の `v` は無視する。Mac 版は桁を順に比べるだけだが、Windows 版には 4.0.2 のような 3 桁のバージョンがあったので、分けて比べるようにした。

## 変更したファイル

### ソース

1. **`Source/Models/UpdateChecker.h`・`.cpp`**（新規）: 機能の本体。名前空間 `mydaw::UpdateChecker`。
   - `checkForUpdates (juce::Component* parent)`: メニューから。
   - `checkAtLaunchIfDue (juce::Component* parent)`: 起動時に 1 回。
   - `isNewer (latest, current)`: バージョンの比較。
   - 通信は `std::thread` を切り離して（detach）行い、結果は `juce::MessageManager::callAsync` でメッセージスレッドに戻す。`juce::URL::createInputStream` に `Accept` と `User-Agent: MyDAW-Windows/<バージョン>` のヘッダー、接続のタイムアウト 15 秒。JSON は `juce::JSON::parse`。
   - ダイアログは `juce::AlertWindow::showAsync`。結果の番号は、ボタン 3 つなら 1・2・0、2 つなら 1・0（`ProjectState::openProjectFile` と同じ扱い）。
   - 確認の多重起動は `std::atomic<bool>` で防ぐ。
2. **`Source/Views/MainDAWView.h`・`.cpp`**: コマンド `checkForUpdates` を `help` と `about` の間に追加。`getAllCommands`、`getCommandInfo`（「Check for Updates…」、カテゴリ Help）、`perform`、ヘルプメニュー（「MyDAW ヘルプ」の下）。
3. **`Source/Main.cpp`**: `initialise()` の最後（プロジェクトを開いたあと）で `UpdateChecker::checkAtLaunchIfDue (mainWindow->getContentComponent())`。
4. **`Source/Models/AppSettings.h`**: キー `UpdateCheckLastDate`（最後に確認した時刻、1970 年からのミリ秒）と `UpdateCheckTestVersion`（テスト用）。
5. **`Source/Views/UpdateNotice.h`・`.cpp`**（新規）: 起動時の案内の枠。`UpdateNotice::show (parent, title, message, onDownload, onReleaseNotes)` で親（メインウインドウの中身）の子として加え、閉じたら自分を消す（`callAsync` で削除）。親の大きさの変化は `ComponentListener` で受けて置き直し、親が消えるときは `componentBeingDeleted` で自分も消える。色は `Theme`（`transportBackground`、縁は `flagBlue`）、文字は `Theme::font`。
6. **`CMakeLists.txt`**: `Source/Models/UpdateChecker.cpp`・`.h` を `Resources.h` の後ろに、`Source/Views/UpdateNotice.cpp`・`.h` を `TunerWindow.h` の後ろに追加。テストのターゲットには入れていない。

### 文字列

- **`Resources/ja.lproj/Localizable.strings`**: Mac 版からコピーした（`sync-mac-strings.ps1` と同じ処理。アップデートの確認の 12 件が増えた）。
- **`Resources/ja.lproj/Windows.strings`**: Windows だけの文を 1 件追加（「Download the installer (Setup.exe) from the release page and run it. …」→「リリースのページからインストーラー（Setup.exe）をダウンロードして実行してください。…」）。Mac 版の「MyDAW.zip をダウンロードして入れ替える」文は使わない。
- 新しい `tr()`／`trFormat()` のキーには、すべて訳があることを Mac で確かめた（`check-strings.ps1` と同じ照合を Python で実行）。

### リリースノートとリリース

- **`ReleaseNotes_jp.md`・`ReleaseNotes_en.md`**（新規、リポジトリ直下）: 全バージョンの変更点を新しい順に書く。4.1（最新版、2026-12-18）、4.0.1・4.0.2（2026-12-15）、4.0（2026-12-14）。最新の見出しは「## 4.1 での変更点（最新版）」「## Changes in 4.1 (Latest)」。各項目の下に「リリース日:」「Released:」の行。
  - 4.1 の項目は、今のリリース v4.1.20261218.2156 の説明の「Changes in 4.1」に、アップデートの確認を 1 行足したもの。
  - MyMaximizer の CLASSIC／MODERN を 4.0.1・4.0.2 に入れたのは推測（4.1 のリリースの説明に載っていなかったため）。違っていたら直す。
- **`scripts/make-release.ps1`**: リリースの説明の SmartScreen の行の後ろに、日本語・英語のリリースノートへのリンクだけを入れる（変更点の一覧は書かない。ユーザーの指示、2026-12-19）。ReleaseNotes_en.md の最初の見出し「## Changes in X.Y (Latest)」の X.Y が `get-build-version.ps1` のバージョン（ビルド日時を除いた部分）と違うときは止まる。UTF-8（BOM 付き）のまま。**Mac には PowerShell がないので実行していない。**

### 書類

- **`docs/manual/OperationManual_jp.html`・`_en.html`**: 第 2 章「インストール」のアンインストールの段落の後ろに、ヒント「新しいバージョンの確認」（英語は「Checking for a new version」）を追加。**PDF はまだ作り直していない。**
- **`docs/PORTING_PLAN_jp.md`**: §16 の「4.1（2026-12-18）」の後ろに、アップデートの確認の項目を追加。

## 確認すること

1. **ビルドとテスト**: `./scripts/build.ps1 -Test`。`UpdateChecker.cpp`・`UpdateNotice.cpp` は、Mac で JUCE 8.0.11 のヘッダーを使った `clang++ -fsyntax-only` を通っているが、MSVC では未確認。
2. **訳の抜け**: `./scripts/check-strings.ps1`。
3. **新しいバージョンがあるとき**（MyDAW を終了してから。起動中だとコマンドラインが今の MyDAW に渡されるだけになる）:
   ```
   MyDAW.exe -UpdateCheckTestVersion 4.0
   ```
   - 約 5 秒後に、メインウインドウの上部中央に「新しいバージョンの MyDAW があります。」の枠が出る。最新のバージョンが 4.1.20261218.2156、使用中が 4.0 と表示される。
   - **リリースノート**: ブラウザでリリースノートが開き、枠は残る。ReleaseNotes をプッシュするまでは GitHub で「ページが見つかりません」になるので、それで正しい。
   - **ダウンロードページを開く**: v4.1.20261218.2156 のリリースのページが開き、枠が閉じる。
   - **あとで**: 枠が閉じる。
   - **枠が出ている間も操作できる**: 再生、メニュー、ファイル → 終了、Alt+F4、ウインドウの × で終了できる。ウインドウの大きさを変えると、枠が上部中央に付いてくる。
   - **手前にないときは待つ**: 起動してすぐ（5 秒以内に）ほかのアプリをクリックして MyDAW を後ろにしておく。枠は出ず、MyDAW を手前に戻すと（2 秒以内に）出る。
   - この起動のまま、ヘルプ → アップデートを確認… では、今までどおりダイアログで同じ案内が出る（「リリースノート」を押すとダイアログが出直す）。
   - 設定の言語を English にして再起動し、英語でも出ることを確かめる。
4. **最新のとき**: 引数なしで起動し、ヘルプ → アップデートを確認… で「最新のバージョンを使用しています。」（今のビルドは 4.1.<今日の日時> で、公開版より新しい）。
5. **失敗したとき**: ネットワークを切って ヘルプ → アップデートを確認…。「アップデートを確認できませんでした。」が出て、**リリースのページを開く** でリリースの一覧が開く（つながってから）。
6. **起動時の 1 日 1 回**: `%APPDATA%\MyDAW\MyDAW.settings` の `UpdateCheckLastDate` が、確認のたびに書かれる。この値を消すと、次の起動で確認する（公開版より新しいビルドなので、何も出ないのが正しい）。テスト用の引数を付けると、24 時間たっていなくても毎回確認する。
7. **ダイアログとの重なり**: `-UpdateCheckTestVersion 4.0` で起動し、5 秒以内に設定（Ctrl+,）を開いておく。閉じてから枠が出る。Windows の標準のファイル選択ダイアログ（開く・保存）がモーダルとして数えられるかは未確認。重なって出ても動作に問題がなければ、それでよい。
8. **終了**: 確認の途中（起動直後の 5 秒あたり）で終了しても、落ちたり固まったりしない。通信のスレッドは切り離してあり、終了後に結果が届いても `callAsync` が受け付けないだけ、という想定。

## PC での確認結果（2026-12-19、Windows で Claude Code が実行）

- **1. ビルドとテスト**: 済み。`./scripts/build.ps1 -Test` で MSVC の Release ビルドが通り、round-trip テスト（mixing／plug-ins／MIDI／Export）もすべて OK。`UpdateChecker.cpp` に警告は出ていない。ソースの修正は不要だった。
- **2. 訳の抜け**: 済み。`./scripts/check-strings.ps1` → OK。
- **API の応答**: `releases/latest` は `tag_name` = `v4.1.20261218.2156`、`html_url` = そのリリースのページを返す。`isNewer` が想定している形と合っている。
- **`make-release.ps1`**: 読んで確かめただけ（`$ProjectDir` は 30 行目で定義済み、見出しの照合の正規表現も ReleaseNotes_en.md の「## Changes in 4.1 (Latest)」に合う）。リリースを作ることになるので実行はしていない。
- **ReleaseNotes のプッシュ**: 済み。`ReleaseNotes_jp.md`・`ReleaseNotes_en.md` だけを先にコミットして main にプッシュした（bca7fc6「Release notes (Japanese and English)」、`check-public.ps1` は OK）。案内の「リリースノート」ボタンで、もうページが開く。ほかの変更はまだコミットしていない。
- **3〜8（画面の確認）**: 済み。ユーザーが確認し、問題なし（2026-12-19）。
- **古いリリースの説明**: v4.1.20261218.2156 の説明から「Changes in 4.1:」の一覧を消し、Mac 版と同じリリースノートへのリンクの 1 行に置き換えた（ユーザーの指示）。
- **コミット・プッシュ・リリース**: 済み（ユーザーの指示）。マニュアルの PDF を作り直し、7c24aaa「Check for Updates (Help menu) and release notes」をプッシュ。`make-release.ps1` で **v4.1.20261219.1210** を公開した（Setup.exe・source.zip・マニュアル PDF 2 つ。`releases/latest` もこのタグ）。説明はリリースノートへのリンクだけになっている。`make-release.ps1` はコミットしていないファイルがあると止まるので、この引継書は実行中だけ一時フォルダーに移した。古いリリース v4.1.20261218.2156 は、そのあとユーザーの指示で消した（タグは残してある）。

## PC での確認結果（2 回目: 起動時の案内を枠にした分、2026-12-19）

Mac で変えたファイル: `Source/Models/UpdateChecker.h`・`.cpp`、`Source/Views/UpdateNotice.h`・`.cpp`（新規）、`CMakeLists.txt`、`docs/PORTING_PLAN_jp.md`。どれもまだコミットしていない。

- **1. ビルドとテスト**: 済み。`./scripts/build.ps1 -Test` で MSVC の Release ビルドが通り（`UpdateNotice.obj`・`UpdateChecker.obj` を作り直した）、警告なし。round-trip テストもすべて OK。ソースの修正は不要だった。
- **2. 訳の抜け**: 済み。`./scripts/check-strings.ps1` → OK（新しい文字列はない。枠のボタンは前と同じキー）。
- **コードを読んで確かめたこと**: 親（メインウインドウの中身）が消えるとき、JUCE 8 の `Component::~Component` は最初に `componentListeners.call(… componentBeingDeleted …)` を呼ぶ（`callExpectingUnregistration` ではないので、そこで `delete this` してもアサートは出ない）。終了時に枠が残っていても、ここで消える。
- **3・7・8（画面の確認）**: 済み。ユーザーが v4.1.20261219.1252 で確認し、問題なし（2026-12-19）。テスト用の起動は前と同じ `MyDAW.exe -UpdateCheckTestVersion 4.0`。**最新のバージョンは 4.1.20261219.1252 と表示される**（上の手順にある 4.1.20261218.2156 のリリースは消したため）。新しい版（v4.1.20261219.1252 の Setup.exe）を入れてから試す。4〜6 はメニューからのダイアログと設定の扱いで、今回は変わっていない。
- **リリースノート**: ユーザーの指示で、4.1 の「アップデートを確認」の行に一言足した（日本語「起動したときの知らせはメインウインドウの上部に出て、出ている間も MyDAW の操作や終了ができます。」、英語も同じ内容）。マニュアルのヒントは案内の出し方に触れていないので変えていない。
- **コミット・プッシュ・リリース**: 済み（ユーザーの指示。画面での確認より先に行った）。912cb77「Launch update notice: a panel on the main window, not a modal alert」をプッシュし、`make-release.ps1` で **v4.1.20261219.1252** を公開した（`releases/latest` もこのタグ）。引継書は前回と同じく実行中だけ一時フォルダーに移した。前のリリース v4.1.20261219.1210 は、そのあとユーザーの指示で消した（タグは残してある）。

## 確認が済んだら

1. `./scripts/make-manual.ps1` でマニュアルの PDF を作り直す。
2. コミットしてプッシュする（ReleaseNotes をプッシュすると、案内の「リリースノート」が開けるようになる）。メッセージの例: 「Check for Updates (Help menu) and release notes」。この引継書はコミットしない。
3. `./scripts/make-release.ps1` で新しいリリースを作る。説明に、変更点の一覧ではなくリリースノートへのリンク（English / 日本語）が入っていることを確かめる。古いリリース v4.1.20261218.2156 を消すかどうかは、ユーザーが決める。
4. 古い版（v4.1.20261218.2156）にはこの機能がないので、そこからの案内は出ない。新しい版を入れたあとで `-UpdateCheckTestVersion 4.0` を付けて起動すれば、新しいリリースが案内に出ることを確かめられる。

## これからの決まり（Mac 版と共通）

- ユーザーに見える変更をしたら、`ReleaseNotes_jp.md`・`ReleaseNotes_en.md` の両方の最新版の項目に 1 行足す。
- バージョンが上がったら、先頭に新しい項目（「（最新版）」「(Latest)」とリリース日）を作り、前の項目から表記を外す。
- GitHub のリリースの説明には変更点を書かず、リリースノートへのリンクだけを載せる（Mac 版も同じ。Mac 版は Update5 for V4.1 で変更済み）。

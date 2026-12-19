<#
.SYNOPSIS
    いまのコミットを GitHub の Release（タグ v<バージョン>.<ビルド日時>。例 v4.1.20261218.2110）として公開する。

.DESCRIPTION
    Mac 版の scripts/make-release.sh と同じ役目。
    1. 作業フォルダーにコミットしていない変更がなく、いまのコミットが GitHub（origin）に push 済みかを確かめる
    2. scripts/make-installer.ps1 でビルド、テスト、検査、インストーラー、完全なソースの zip を作る
       （-NoBuild でビルドとテストを省く）
    3. gh release create で、タグ v<バージョン>.<ビルド日時>（MyDAW の画面に出るもの。scripts/get-build-version.ps1）をいまのコミットに付け、
       MyDAW-<バージョン>.<ビルド日時>-Setup.exe、MyDAW-<バージョン>.<ビルド日時>-source.zip と、操作マニュアルの PDF
       （docs/manual/OperationManual_jp.pdf・_en.pdf。scripts/make-manual.ps1 で作ってコミットしておく）を添付する
    リリースノートは英語で、ASIO のロゴと商標の表記を入れる（Steinberg ASIO Usage Guidelines）。
    変更点は書かず、ReleaseNotes_en.md・ReleaseNotes_jp.md（全バージョンの変更点。ヘルプ → アップデートを確認… からも開く）
    へのリンクだけを付ける。ReleaseNotes_en.md の最初の見出し「## Changes in X.Y (Latest)」の X.Y がバージョンと合わないときは止まる。
    GitHub CLI（gh）でログインしておくこと。-Draft で下書きとして作る（下書きにはまだタグがないので、
    公開は GitHub の画面か、gh api の PATCH repos/<repo>/releases/<id> で draft=false にする）。

.EXAMPLE
    ./scripts/make-release.ps1
    ./scripts/make-release.ps1 -Draft
#>
param(
    [switch]$Draft,
    [switch]$NoBuild,
    [string]$OutputDir = (Join-Path $env:LOCALAPPDATA 'MyDAW-Windows\release')
)

$ErrorActionPreference = 'Stop'
$ProjectDir = Split-Path -Parent $PSScriptRoot
$Repository = 'ToshiSoftware/MyDAW-Windows'

function Invoke-Git { $out = & git -C $ProjectDir @args; if ($LASTEXITCODE -ne 0) { throw "git $args に失敗しました。" }; $out }

# 1. The release is exactly what is committed and pushed.
if (Invoke-Git status --porcelain) { throw 'コミットしていない変更があります。先にコミットしてください。' }
Invoke-Git fetch -q origin | Out-Null
$head = Invoke-Git rev-parse HEAD
if (-not (Invoke-Git branch -r --contains $head)) { throw 'いまのコミットが GitHub にありません。先に git push してください。' }

# 2. Installer and complete source.
& (Join-Path $PSScriptRoot 'make-installer.ps1') -NoBuild:$NoBuild -OutputDir $OutputDir
# The version with the build time, as MyDAW shows it (e.g. 4.1.20261218.2110), as the Mac
# version's releases carry theirs: the tag, the title and the file names.
$Version = & (Join-Path $PSScriptRoot 'get-build-version.ps1')
$Tag = "v$Version"
$manualDir = Join-Path $ProjectDir 'docs\manual'
$assets = @((Join-Path $OutputDir "MyDAW-$Version-Setup.exe"), (Join-Path $OutputDir "MyDAW-$Version-source.zip"),
            (Join-Path $manualDir 'OperationManual_en.pdf'), (Join-Path $manualDir 'OperationManual_jp.pdf'))
foreach ($asset in $assets) { if (-not (Test-Path $asset)) { throw "見つかりません: $asset" } }

# ReleaseNotes_en.md must have the latest version on top.
$releaseVersion = $Version -replace '\.\d{8}\.\d{4}$', ''
$latestHeading = $null
foreach ($line in [IO.File]::ReadAllLines((Join-Path $ProjectDir 'ReleaseNotes_en.md'), [Text.Encoding]::UTF8)) {
    if ($line -match '^## (Changes in .+?)(?: \(Latest\))?$') { $latestHeading = $Matches[1]; break }
}
if ($latestHeading -ne "Changes in $releaseVersion") { throw "ReleaseNotes_en.md の最初の見出し「$latestHeading」がバージョン $Version と合いません。" }
$releaseNotesLinks = "Release notes: [English](https://github.com/$Repository/blob/main/ReleaseNotes_en.md) / [日本語](https://github.com/$Repository/blob/main/ReleaseNotes_jp.md)"

# 3. The release.
$logo = "https://raw.githubusercontent.com/$Repository/$Tag/ThirdParty/ASIOSDK/Steinberg%20ASIO%20Logo%20Artwork/ASIO-compatible-logo-Steinberg-TM-BW.png"
$notes = @"
MyDAW $Version for Windows (64-bit Windows 10 or 11):

- ``MyDAW-$Version-Setup.exe``: the installer. It can install for all users or for the current user only, and can associate ``.mydaw`` files with MyDAW.
- ``MyDAW-$Version-source.zip``: the complete corresponding source, including JUCE, the ASIO SDK files and LAME (AGPLv3 / GPLv3 / LGPL).
- ``OperationManual_en.pdf`` / ``OperationManual_jp.pdf``: the operation manual in English / Japanese. The installer also installs it: in MyDAW, choose Help → MyDAW Help (F1).

The installer is not code-signed, so Windows SmartScreen may warn when you run it: choose "More info" → "Run anyway".

$releaseNotesLinks

Operation Manuals:

- English: OperationManual_en.pdf
- Japanese: OperationManual_jp.pdf

Sample projects:

The sample projects can be found in the [Release folder for the Mac version](https://github.com/ToshiSoftware/MyDAW/releases).

- BlueNightGlass.zip: (15 tracks, Contemporary Jazz)
- MyFirstFunk_FULL.zip: (22 tracks, Funk Instrumental)
- PracticalLife_SHORT.zip: (10 tracks, Piano Instrumental)
- FuwariYurari_SHORT.zip: (17 tracks, Vocal Song)
- BalloonAdventure_SHORT.zip: (13 tracks, Guitar Instrumental)

Link:

- [Mac Version](https://github.com/ToshiSoftware/MyDAW/releases)

Note:

Supports ASIO® and WASAPI audio devices and VST3 plug-ins.

<img src="$logo" alt="ASIO Compatible" height="60">

ASIO is a registered trademark of Steinberg Media Technologies GmbH.
"@
$notesFile = Join-Path $OutputDir 'release-notes.md'
[IO.File]::WriteAllText($notesFile, $notes, (New-Object Text.UTF8Encoding $false))

$arguments = @('release', 'create', $Tag) + $assets + @('--repo', $Repository, '--target', $head, '--title', "MyDAW $Version for Windows", '--notes-file', $notesFile)
if ($Draft) { $arguments += '--draft' }
& gh @arguments
if ($LASTEXITCODE -ne 0) { throw 'gh release create に失敗しました。' }

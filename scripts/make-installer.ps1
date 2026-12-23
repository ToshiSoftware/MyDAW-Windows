<#
.SYNOPSIS
    配布用のインストーラー（MyDAW-<バージョン>.<ビルド日時>-Setup.exe）と、完全なソースの zip を作る。

.DESCRIPTION
    1. scripts/build.ps1 -Test で Release をビルドしてテストする（-NoBuild で省略）
    2. 配布するファイルを stage フォルダーに集める:
       MyDAW.exe、mydaw-mcp.exe、libmp3lame.dll、LAME-COPYING.txt、LICENSE、THIRD_PARTY_NOTICES.md、licenses\、
       操作マニュアルの PDF（docs\manual。scripts/make-manual.ps1 で作っておく）
    3. scripts/check-public.ps1 で、リポジトリと配布するファイルに非公開の名前がないか調べ、
       scripts/check-strings.ps1 で日本語訳の抜けを調べる（どちらも、あれば止まる）
    4. Inno Setup 6（ISCC.exe）で installer/MyDAW.iss をコンパイルする
    5. scripts/make-source-zip.ps1 で完全なソースの zip を作る
    出力は %LOCALAPPDATA%\MyDAW-Windows\release（Google ドライブの外）。バージョンは CMakeLists.txt の
    project(MyDAW VERSION …) と、ビルドした日時（exe が表示するもの。例 4.1.20261218.2110）から取る。GitHub への公開（タグと Releases）は scripts/make-release.ps1 で行う。

.EXAMPLE
    ./scripts/make-installer.ps1
    ./scripts/make-installer.ps1 -NoBuild
#>
param(
    [switch]$NoBuild,
    [string]$OutputDir = (Join-Path $env:LOCALAPPDATA 'MyDAW-Windows\release'),
    [string]$BuildDir = (Join-Path $env:LOCALAPPDATA 'MyDAW-Windows\build')
)

$ErrorActionPreference = 'Stop'
$ProjectDir = Split-Path -Parent $PSScriptRoot

$cmakeLists = Get-Content (Join-Path $ProjectDir 'CMakeLists.txt') -Raw
if ($cmakeLists -notmatch 'project\(MyDAW VERSION (\d+\.\d+(?:\.\d+)?)') { throw 'CMakeLists.txt からバージョンを読めません。' }
$Version = $Matches[1]
Write-Host "MyDAW $Version"

# 1. Build and test.
if (-not $NoBuild) {
    & (Join-Path $PSScriptRoot 'build.ps1') -Config Release -BuildDir $BuildDir -Test
}
# The version with the build time that the exe shows (cmake/WriteBuildStamp.cmake), e.g.
# 4.1.20261218.2110: the names of the installer and the zip.
$FullVersion = & (Join-Path $PSScriptRoot 'get-build-version.ps1') -BuildDir $BuildDir
if (-not $FullVersion.StartsWith("$Version.")) { throw "ビルドのバージョン（$FullVersion）が CMakeLists.txt（$Version）と合いません。ビルドし直してください。" }
Write-Host "MyDAW $FullVersion"
$artefacts = Join-Path $BuildDir 'MyDAW_artefacts\Release'
$icon = Join-Path $BuildDir 'MyDAW_artefacts\JuceLibraryCode\icon.ico'
foreach ($required in @('MyDAW.exe', 'mydaw-mcp.exe', 'libmp3lame.dll', 'LAME-COPYING.txt')) {
    if (-not (Test-Path (Join-Path $artefacts $required))) { throw "見つかりません: $required（scripts/build.ps1 を実行してください）" }
}

# 2. Stage what is distributed.
$stage = Join-Path $OutputDir 'stage'
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage -Confirm:$false }
New-Item -ItemType Directory -Force $stage, (Join-Path $stage 'licenses') | Out-Null
Copy-Item (Join-Path $artefacts 'MyDAW.exe'), (Join-Path $artefacts 'mydaw-mcp.exe'), (Join-Path $artefacts 'libmp3lame.dll'), (Join-Path $artefacts 'LAME-COPYING.txt') $stage
Copy-Item (Join-Path $ProjectDir 'LICENSE'), (Join-Path $ProjectDir 'THIRD_PARTY_NOTICES.md') $stage
Copy-Item (Join-Path $ProjectDir 'licenses\*') (Join-Path $stage 'licenses')
# The manual PDFs that F1 opens. They are made from the HTML beside them; warn when one looks older.
foreach ($lang in 'jp', 'en') {
    $pdf = Join-Path $ProjectDir "docs\manual\OperationManual_$lang.pdf"
    $html = Join-Path $ProjectDir "docs\manual\OperationManual_$lang.html"
    if (-not (Test-Path $pdf)) { throw "見つかりません: $pdf（scripts/make-manual.ps1 を実行してください）" }
    if ((Get-Item $html).LastWriteTime -gt (Get-Item $pdf).LastWriteTime) {
        Write-Warning "$pdf が HTML より古いようです。scripts/make-manual.ps1 で作り直してください。"
    }
    Copy-Item $pdf $stage
}

# 3. Nothing private goes out, and every GUI string has its Japanese translation.
& (Join-Path $PSScriptRoot 'check-public.ps1') -Stage $stage
if ($LASTEXITCODE -ne 0) { throw 'check-public で見つかったものがあります。直してからやり直してください。' }
& (Join-Path $PSScriptRoot 'check-strings.ps1')
if ($LASTEXITCODE -ne 0) { throw '日本語訳のない文字列があります（Resources/ja.lproj/Windows.strings に足してください）。' }

# 4. The installer.
$iscc = @("${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe", "$env:ProgramFiles\Inno Setup 6\ISCC.exe",
          "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) { throw 'Inno Setup 6 が見つかりません（https://jrsoftware.org/isinfo.php）。' }
& $iscc /Q "/DAppVersion=$Version" "/DDisplayVersion=$FullVersion" "/DStageDir=$stage" "/DOutputDir=$OutputDir" "/DSetupIcon=$icon" (Join-Path $ProjectDir 'installer\MyDAW.iss')
if ($LASTEXITCODE -ne 0) { throw 'インストーラーのコンパイルに失敗しました。' }
Write-Host "Installer: $(Join-Path $OutputDir "MyDAW-$FullVersion-Setup.exe")"

# 5. The complete source.
& (Join-Path $PSScriptRoot 'make-source-zip.ps1') -Version $FullVersion -OutputDir $OutputDir -BuildDir $BuildDir

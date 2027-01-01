<#
.SYNOPSIS
    リリースに添付する「完全なソースの zip」を作る（AGPLv3 と、ASIO SDK の GPLv3・LAME の LGPL のため。docs/PORTING_PLAN_jp.md §4）。

.DESCRIPTION
    中身（zip の中の MyDAW-Windows-<バージョン>\ の下）:
      - このリポジトリの公開するファイル（.gitignore と同じ規則。ASIO SDK は使うヘッダー・ライセンス・ロゴだけ）
      - ThirdParty\JUCE: ビルドに使った JUCE のソース（CMake が取ってきた build\_deps\juce-src）
      - ThirdParty\LAME\lame-<版>.tar.gz: libmp3lame.dll のもとの LAME のソース（scripts/build-lame.ps1 の取ってきたもの）
    展開したフォルダーで scripts/build.ps1 を実行すれば、ネットにつながずに同じものがビルドできる
    （CMake は ThirdParty\JUCE を、build-lame.ps1 は ThirdParty\LAME を使う）。

.EXAMPLE
    ./scripts/make-source-zip.ps1 -Version 4.0.0 -OutputDir "$env:LOCALAPPDATA\MyDAW-Windows\release"
#>
param(
    [Parameter(Mandatory)] [string]$Version,
    [Parameter(Mandatory)] [string]$OutputDir,
    [string]$BuildDir = (Join-Path $env:LOCALAPPDATA 'MyDAW-Windows\build')
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$ProjectDir = Split-Path -Parent $PSScriptRoot
$LameVersion = '3.100'
$JuceDir = Join-Path $BuildDir '_deps\juce-src'
$LameTarball = Join-Path $env:LOCALAPPDATA "MyDAW-Windows\lame\lame-$LameVersion.tar.gz"
foreach ($required in @((Join-Path $JuceDir 'CMakeLists.txt'), $LameTarball)) {
    if (-not (Test-Path $required)) { throw "見つかりません: $required（先に scripts/build.ps1 を実行してください）" }
}

# The repository's files, by the rules of .gitignore.
$allowedAsio = @(
    'ThirdParty\ASIOSDK\LICENSE.txt',
    'ThirdParty\ASIOSDK\changes.txt',
    'ThirdParty\ASIOSDK\common\LICENSE.txt',
    'ThirdParty\ASIOSDK\common\asio.h',
    'ThirdParty\ASIOSDK\common\asiosys.h',
    'ThirdParty\ASIOSDK\common\iasiodrv.h'
)
function Test-Published([string]$relative) {
    # .git: a folder, or a file with the path of the git dir on this PC.
    if ($relative -match '^\.git(\\|$)') { return $false }
    if ($relative -match '^(build|out|\.vs|\.vscode)\\') { return $false }
    if ($relative -eq '.claude\settings.local.json' -or $relative -match '\.user$' -or $relative -match '(^|\\)desktop\.ini$') { return $false }
    if ($relative -match '^ThirdParty\\') {
        if ($relative -eq 'ThirdParty\.gitkeep' -or $allowedAsio -contains $relative) { return $true }
        # Committed whole: Signalsmith Stretch and Linear (MIT), the ARA SDK's interface headers (Apache 2.0).
        if ($relative -match '^ThirdParty\\(signalsmith|ara)\\') { return $true }
        return $relative -match '^ThirdParty\\ASIOSDK\\Steinberg ASIO Logo Artwork\\[^\\]+\.(png|svg)$'
    }
    return $true
}

New-Item -ItemType Directory -Force $OutputDir | Out-Null
$zipPath = Join-Path $OutputDir "MyDAW-$Version-source.zip"
if (Test-Path $zipPath) { Remove-Item $zipPath -Confirm:$false }
$root = "MyDAW-Windows-$Version"

$zip = [IO.Compression.ZipFile]::Open($zipPath, 'Create')
try {
    function Add-Entry([string]$file, [string]$name) {
        # "/" separators, so that every unzip tool makes folders.
        [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $file, "$root/$($name -replace '\\', '/')", 'Optimal') | Out-Null
    }
    $count = 0
    foreach ($file in Get-ChildItem $ProjectDir -Recurse -File -Force) {
        $relative = $file.FullName.Substring($ProjectDir.Length + 1)
        if (Test-Published $relative) { Add-Entry $file.FullName $relative; $count++ }
    }
    foreach ($file in Get-ChildItem $JuceDir -Recurse -File -Force) {
        $relative = $file.FullName.Substring($JuceDir.Length + 1)
        if ($relative -match '^\.git(\\|$)') { continue }
        Add-Entry $file.FullName "ThirdParty\JUCE\$relative"; $count++
    }
    Add-Entry $LameTarball "ThirdParty\LAME\lame-$LameVersion.tar.gz"; $count++
}
finally {
    $zip.Dispose()
}
Write-Host ("Source zip: {0} ({1} files, {2:N1} MB)" -f $zipPath, $count, ((Get-Item $zipPath).Length / 1MB))

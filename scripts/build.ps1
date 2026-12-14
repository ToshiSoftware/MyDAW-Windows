<#
.SYNOPSIS
    MyDAW for Windows をビルドする（必要なら起動する）。

.DESCRIPTION
    Google ドライブ上で直接ビルドすると同期とファイルロックで遅く・不安定になるため、
    ビルドフォルダーは既定でローカル（%LOCALAPPDATA%\MyDAW-Windows\build）に置く。

.EXAMPLE
    ./scripts/build.ps1                 # Release ビルド
    ./scripts/build.ps1 -Config Debug -Run
    ./scripts/build.ps1 -NoAsio         # ASIO なし（ThirdParty/ASIOSDK があれば既定で有効）
    ./scripts/build.ps1 -Test           # ビルド後に .mydaw 互換テスト（tests/）を実行
    ./scripts/build.ps1 -NoLame         # MP3 エンコーダー（libmp3lame.dll）を置かない

    MyDAW.exe の隣には、scripts/build-lame.ps1 でソースから作った libmp3lame.dll（LGPL）と
    LAME-COPYING.txt を置く（初回だけ LAME のソースのダウンロードとビルドをする）。
#>
param(
    [ValidateSet('Debug', 'Release', 'RelWithDebInfo')]
    [string]$Config = 'Release',
    [string]$BuildDir = (Join-Path $env:LOCALAPPDATA 'MyDAW-Windows\build'),
    [switch]$NoAsio,
    [switch]$NoLame,
    [switch]$Clean,
    [switch]$Test,
    [switch]$Run
)

$ErrorActionPreference = 'Stop'
$SourceDir = Split-Path -Parent $PSScriptRoot

# --- CMake (3.22 以上) -------------------------------------------------------
# インストール直後でもシェルを開き直さずに済むよう、PATH をレジストリから読み直す
$env:Path = [Environment]::GetEnvironmentVariable('Path', 'Machine') + ';' +
            [Environment]::GetEnvironmentVariable('Path', 'User')
$cmake = (Get-Command cmake -ErrorAction SilentlyContinue).Source
foreach ($candidate in @("$env:LOCALAPPDATA\Microsoft\WinGet\Links\cmake.exe",   # winget (Links)
                         "$env:ProgramFiles\CMake\bin\cmake.exe")) {             # MSI installer
    if (-not $cmake -and (Test-Path $candidate)) { $cmake = $candidate }
}
if (-not $cmake) { throw 'CMake が見つかりません。README_jp.md の「開発環境の準備」を参照してください。' }

$ver = [version]((& $cmake --version | Select-Object -First 1) -replace '^cmake version (\d+\.\d+\.\d+).*$', '$1')
if ($ver -lt [version]'3.22.0') { throw "CMake $ver は古すぎます（3.22 以上が必要）。" }

# --- Visual Studio のジェネレーター -------------------------------------------
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vsMajor = & $vswhere -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property catalog_productLineVersion
$generator = switch ($vsMajor) {
    '2022'  { 'Visual Studio 17 2022' }
    '2019'  { 'Visual Studio 16 2019' }
    default { throw 'C++ ツール付きの Visual Studio 2019/2022 が見つかりません。' }
}

# --- Configure / Build -------------------------------------------------------
if ($Clean -and (Test-Path $BuildDir)) { Remove-Item -Recurse -Force $BuildDir -Confirm:$false }

$cmakeArgs = @('-S', $SourceDir, '-B', $BuildDir, '-G', $generator, '-A', 'x64')
if ($NoAsio) { $cmakeArgs += '-DMYDAW_ENABLE_ASIO=OFF' }
& $cmake @cmakeArgs
if ($LASTEXITCODE -ne 0) { throw 'CMake の構成に失敗しました。' }

& $cmake --build $BuildDir --config $Config --parallel
if ($LASTEXITCODE -ne 0) { throw 'ビルドに失敗しました。' }

$exe = Join-Path $BuildDir "MyDAW_artefacts\$Config\MyDAW.exe"
Write-Host "Built: $exe"

if (-not $NoLame) {
    & (Join-Path $PSScriptRoot 'build-lame.ps1') -Destination (Split-Path -Parent $exe)
}

if ($Test) {
    # MP3 の書き出しのテストは、exe の隣の DLL を使う。
    if (-not $NoLame -and -not $env:MYDAW_LAME_DIR) { $env:MYDAW_LAME_DIR = Split-Path -Parent $exe }
    & (Join-Path $BuildDir "MyDAWTests_artefacts\$Config\MyDAWTests.exe")
    if ($LASTEXITCODE -ne 0) { throw '.mydaw 互換テストに失敗しました。' }
}

if ($Run) { Start-Process $exe }

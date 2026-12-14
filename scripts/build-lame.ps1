<#
.SYNOPSIS
    MP3 エンコーダー LAME（LGPL）の libmp3lame.dll をソースからビルドする（Mac 版の scripts/build-lame.sh と同じ役目）。

.DESCRIPTION
    公式のソース（LAME 3.100、SourceForge）を一度だけダウンロードし、SHA-256 を確かめてから、
    scripts/lame/CMakeLists.txt で MSVC の x64 DLL を作る。作業はすべて
    %LOCALAPPDATA%\MyDAW-Windows\lame（Google ドライブの外）で行い、できた DLL は次回から再利用する。
    -Destination を付けると、そのフォルダーに libmp3lame.dll と LAME-COPYING.txt（LAME のライセンス）を置く。
    MyDAW は DLL を実行時に読み込むので、DLL は差し替えできる別のライブラリのまま。

.EXAMPLE
    ./scripts/build-lame.ps1 -Destination "$env:LOCALAPPDATA\MyDAW-Windows\build\MyDAW_artefacts\Release"
#>
param(
    [string]$Destination,
    [switch]$Rebuild
)

$ErrorActionPreference = 'Stop'
$LameVersion = '3.100'
$LameSha256 = 'ddfe36cab873794038ae2c1210557ad34857a4b6bdc515785d1da9e175b1da1e'
$CacheDir = Join-Path $env:LOCALAPPDATA 'MyDAW-Windows\lame'
$Tarball = Join-Path $CacheDir "lame-$LameVersion.tar.gz"
$SourceDir = Join-Path $CacheDir "lame-$LameVersion-src"
$BuildDir = Join-Path $CacheDir "lame-$LameVersion-build"
$OutDir = Join-Path $CacheDir "lame-$LameVersion-lib"
$Dll = Join-Path $OutDir 'libmp3lame.dll'
$Copying = Join-Path $OutDir 'LAME-COPYING.txt'

if ($Rebuild -or -not (Test-Path $Dll)) {
    Write-Host "Building LAME $LameVersion..."
    New-Item -ItemType Directory -Force $CacheDir | Out-Null
    # 完全なソースの zip（scripts/make-source-zip.ps1）には ThirdParty\LAME に同じ tarball が入っている。
    $bundled = Join-Path (Split-Path -Parent $PSScriptRoot) "ThirdParty\LAME\lame-$LameVersion.tar.gz"
    if (-not (Test-Path $Tarball) -and (Test-Path $bundled)) { Copy-Item $bundled $Tarball }
    if (-not (Test-Path $Tarball)) {
        $url = "https://downloads.sourceforge.net/project/lame/lame/$LameVersion/lame-$LameVersion.tar.gz"
        # SourceForge は既定の User-Agent だとダウンロードページの HTML を返すことがある。
        Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile $Tarball -UserAgent 'curl/8.0'
    }
    $hash = (Get-FileHash $Tarball -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($hash -ne $LameSha256) {
        Remove-Item $Tarball -Confirm:$false
        throw "LAME のソースの SHA-256 が一致しません（$hash）。ダウンロードし直してください。"
    }

    foreach ($dir in @($SourceDir, $BuildDir, $OutDir)) {
        if (Test-Path $dir) { Remove-Item -Recurse -Force $dir -Confirm:$false }
    }
    New-Item -ItemType Directory $SourceDir, $OutDir | Out-Null
    tar -xzf $Tarball -C $SourceDir --strip-components 1
    if ($LASTEXITCODE -ne 0) { throw 'LAME のソースを展開できませんでした。' }

    # build.ps1 と同じく、CMake と Visual Studio のジェネレーターを探す。
    $env:Path = [Environment]::GetEnvironmentVariable('Path', 'Machine') + ';' +
                [Environment]::GetEnvironmentVariable('Path', 'User')
    $cmake = (Get-Command cmake -ErrorAction SilentlyContinue).Source
    foreach ($candidate in @("$env:LOCALAPPDATA\Microsoft\WinGet\Links\cmake.exe", "$env:ProgramFiles\CMake\bin\cmake.exe")) {
        if (-not $cmake -and (Test-Path $candidate)) { $cmake = $candidate }
    }
    if (-not $cmake) { throw 'CMake が見つかりません。' }
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vsMajor = & $vswhere -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property catalog_productLineVersion
    $generator = switch ($vsMajor) {
        '2022'  { 'Visual Studio 17 2022' }
        '2019'  { 'Visual Studio 16 2019' }
        default { throw 'C++ ツール付きの Visual Studio 2019/2022 が見つかりません。' }
    }

    $log = Join-Path $CacheDir 'lame-build.log'
    & $cmake -S (Join-Path $PSScriptRoot 'lame') -B $BuildDir -G $generator -A x64 "-DLAME_SOURCE_DIR=$SourceDir" > $log
    if ($LASTEXITCODE -ne 0) { throw "LAME の CMake の構成に失敗しました（$log）。" }
    & $cmake --build $BuildDir --config Release --parallel >> $log
    if ($LASTEXITCODE -ne 0) { throw "LAME のビルドに失敗しました（$log）。" }

    Copy-Item (Join-Path $BuildDir 'Release\libmp3lame.dll') $Dll
    Copy-Item (Join-Path $SourceDir 'COPYING') $Copying
}

if ($Destination) {
    New-Item -ItemType Directory -Force $Destination | Out-Null
    Copy-Item $Dll, $Copying $Destination -Force
    Write-Host "LAME: $(Join-Path $Destination 'libmp3lame.dll')"
}

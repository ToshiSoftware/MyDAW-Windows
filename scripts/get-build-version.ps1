<#
.SYNOPSIS
    ビルドしたバージョン（ビルド日時付き。例 4.1.20261218.2110）を返す。

.DESCRIPTION
    cmake/WriteBuildStamp.cmake がビルドのたびに書く <BuildDir>\generated\BuildStamp.cpp から読む。
    MyDAW の画面（トップ画面、About）に出るものと同じ。make-installer.ps1 と make-release.ps1 が、
    インストーラーと zip の名前、GitHub の Release のタグに使う。

.EXAMPLE
    ./scripts/get-build-version.ps1
#>
param(
    [string]$BuildDir = (Join-Path $env:LOCALAPPDATA 'MyDAW-Windows\build')
)

$ErrorActionPreference = 'Stop'
$stamp = Join-Path $BuildDir 'generated\BuildStamp.cpp'
if (-not (Test-Path $stamp)) { throw "見つかりません: $stamp（scripts/build.ps1 を実行してください）" }
if ((Get-Content $stamp -Raw) -notmatch 'version = "(\d+\.\d+(?:\.\d+)?\.\d{8}\.\d{4})"') { throw "$stamp からバージョンを読めません。" }
$Matches[1]

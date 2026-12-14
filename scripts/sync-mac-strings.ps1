<#
.SYNOPSIS
    Mac 版の日本語訳（Localizable.strings）を Windows 版にコピーする。

.DESCRIPTION
    Windows 版の訳は、Mac 版の ../MyDAW/Resources/ja.lproj/Localizable.strings をそのまま使う
    （キーは英語の文字列）。Mac 版で訳を追加・変更したら、これを実行してからビルドする。
    Windows 版だけの文字列は Resources/ja.lproj/Windows.strings に書く（こちらはコピーしない）。

.EXAMPLE
    ./scripts/sync-mac-strings.ps1
    ./scripts/sync-mac-strings.ps1 -MacDir D:\src\MyDAW
#>
param(
    [string]$MacDir = (Join-Path (Split-Path -Parent (Split-Path -Parent $PSScriptRoot)) 'MyDAW')
)

$ErrorActionPreference = 'Stop'
$source = Join-Path $MacDir 'Resources\ja.lproj\Localizable.strings'
$target = Join-Path (Split-Path -Parent $PSScriptRoot) 'Resources\ja.lproj\Localizable.strings'

if (-not (Test-Path $source)) { throw "Mac 版の訳が見つかりません: $source" }

if ((Test-Path $target) -and ((Get-FileHash $source).Hash -eq (Get-FileHash $target).Hash)) {
    Write-Host '変更はありません。'
    return
}
Copy-Item $source $target -Force
Write-Host "コピーしました: $source -> $target"
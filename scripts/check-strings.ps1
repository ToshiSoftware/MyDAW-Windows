<#
.SYNOPSIS
    GUI の文字列に日本語訳の抜けがないかを確かめる。

.DESCRIPTION
    Source の tr("…") と trFormat("…") の英語のキー（文字列リテラルそのもの）が、
    Resources/ja.lproj/Localizable.strings（Mac 版の写し）か Windows.strings にあるかを調べる。
    リテラルではないキー（変数など）は調べられないので対象外。
    訳のないキーを一覧にして終了コード 1 で終わる。Windows だけの文字列の訳は Windows.strings に足す。

.EXAMPLE
    ./scripts/check-strings.ps1
#>
$ErrorActionPreference = 'Stop'
$ProjectDir = Split-Path -Parent $PSScriptRoot

# Keys of a .strings file, as written between the quotes (escapes kept).
function Get-StringsKeys([string]$path) {
    $text = [IO.File]::ReadAllText($path, [Text.Encoding]::UTF8)
    [regex]::Matches($text, '(?m)^\s*"((?:[^"\\]|\\.)*)"\s*=\s*"(?:[^"\\]|\\.)*"\s*;') | ForEach-Object { $_.Groups[1].Value }
}

$known = New-Object 'System.Collections.Generic.HashSet[string]'
foreach ($file in 'Localizable.strings', 'Windows.strings') {
    foreach ($key in Get-StringsKeys (Join-Path $ProjectDir "Resources\ja.lproj\$file")) { [void]$known.Add($key) }
}

$missing = [ordered]@{}
foreach ($file in Get-ChildItem (Join-Path $ProjectDir 'Source') -Recurse -Include *.cpp, *.h) {
    $text = [IO.File]::ReadAllText($file.FullName, [Text.Encoding]::UTF8)
    foreach ($m in [regex]::Matches($text, '\btr(?:Format)?\s*\(\s*"((?:[^"\\]|\\.)*)"')) {
        # "\xe2\x80\xa6" (UTF-8 bytes written as escapes) is "…" in the .strings file.
        $key = [regex]::Replace($m.Groups[1].Value, '(?:\\x[0-9A-Fa-f]{2})+', {
            param($run)
            $bytes = [regex]::Matches($run.Value, '[0-9A-Fa-f]{2}') | ForEach-Object { [Convert]::ToByte($_.Value, 16) }
            [Text.Encoding]::UTF8.GetString([byte[]]$bytes)
        })
        if ($key -and -not $known.Contains($key) -and -not $missing.Contains($key)) {
            $line = ($text.Substring(0, $m.Index) -split "`n").Count
            $missing[$key] = "$($file.FullName.Substring($ProjectDir.Length + 1)):$line"
        }
    }
}

if ($missing.Count -eq 0) {
    Write-Host 'check-strings: OK'
    exit 0
}
foreach ($entry in $missing.GetEnumerator()) { Write-Host ("{0}  `"{1}`"" -f $entry.Value, $entry.Key) }
Write-Host "check-strings: $($missing.Count) string(s) without a Japanese translation"
exit 1

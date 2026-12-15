<#
.SYNOPSIS
    公開するものに、非公開の名前やほかの会社の製品名が入っていないかを確かめる（Mac 版の scripts/check-public.sh と同じ役目）。

.DESCRIPTION
    単語リストは非公開（隠す名前そのものが書いてある）なので、リポジトリには置かず、場所も書かない。
    場所は -WordsFile、環境変数 CHECK_PUBLIC_WORDS、またはこの PC だけの設定ファイル
    %LOCALAPPDATA%\MyDAW-Windows\check-public-words.path（1 行目にリストのフルパス）の順に探す。
    リストが見つからなければ失敗する（調べずに通すことはしない）。
    リストの各行は正規表現として扱い、Mac 版の grep -E と同じく大文字・小文字を区別する。

    調べるもの:
      - リポジトリの公開するファイル（ThirdParty とビルド結果を除く、テキストのファイル）
      - -Stage で渡したフォルダーの全ファイル（配布するもの）。exe や DLL は、4 文字以上の
        ASCII と UTF-16 の文字列を取り出して調べる（Mac 版の strings -n 4 と同じ）。
        ただし、JUCE のソース（-LibrarySource、既定はビルドが取ってきた JUCE の modules）に
        同じ文字列リテラル（"…"）としてあるものは、JUCE 由来として表示だけして失敗にしない。
        例: General MIDI の音色名の表、プラグインのホスト名の判定。MyDAW 自身のソースは
        上のリポジトリの検査で別に調べているので、この例外で MyDAW の文字列が見逃されることはない。
    見つかれば内容を表示して終了コード 1 で終わる。

.EXAMPLE
    ./scripts/check-public.ps1
    ./scripts/check-public.ps1 -Stage "$env:LOCALAPPDATA\MyDAW-Windows\release\stage"
#>
param(
    [string]$Stage,
    [string]$WordsFile,
    [string]$LibrarySource = (Join-Path $env:LOCALAPPDATA 'MyDAW-Windows\build\_deps\juce-src\modules')
)

$ErrorActionPreference = 'Stop'
$ProjectDir = Split-Path -Parent $PSScriptRoot
if (-not $WordsFile) { $WordsFile = $env:CHECK_PUBLIC_WORDS }
$pathFile = Join-Path $env:LOCALAPPDATA 'MyDAW-Windows\check-public-words.path'
if (-not $WordsFile -and (Test-Path $pathFile)) { $WordsFile = (Get-Content $pathFile -Encoding UTF8 -TotalCount 1).Trim() }
if (-not $WordsFile -or -not (Test-Path $WordsFile)) {
    Write-Error "check-public: word list not found: $WordsFile"
    exit 1
}
$words = Get-Content $WordsFile -Encoding UTF8 | Where-Object { $_ -notmatch '^\s*(#|$)' } | ForEach-Object { $_.Trim() }
$pattern = [regex]::new(($words -join '|'))

$script:status = 0
function Report([string]$what, [string[]]$lines) {
    Write-Host "check-public: ${what}:" -ForegroundColor Red
    $lines | Select-Object -First 10 | ForEach-Object { Write-Host ('  ' + $(if ($_.Length -gt 160) { $_.Substring(0, 160) } else { $_ })) }
    $script:status = 1
}

function Find-InLines([string[]]$lines) {
    $lines | Where-Object { $pattern.IsMatch($_) }
}

# Strings of at least 4 printable characters, ASCII and UTF-16LE (as `strings -a -n 4`).
function Get-BinaryStrings([string]$path) {
    $bytes = [IO.File]::ReadAllBytes($path)
    $latin = [Text.Encoding]::GetEncoding(28591).GetString($bytes)
    [regex]::Matches($latin, '[\x20-\x7E]{4,}') | ForEach-Object { $_.Value }
    $wide = [Text.Encoding]::Unicode.GetString($bytes, 0, $bytes.Length - ($bytes.Length % 2))
    [regex]::Matches($wide, '[\x20-\x7E]{4,}') | ForEach-Object { $_.Value }
    if ($bytes.Length -gt 1) {
        $wide = [Text.Encoding]::Unicode.GetString($bytes, 1, ($bytes.Length - 1) - (($bytes.Length - 1) % 2))
        [regex]::Matches($wide, '[\x20-\x7E]{4,}') | ForEach-Object { $_.Value }
    }
}

$textExtensions = '.cpp', '.h', '.md', '.txt', '.strings', '.ps1', '.iss', '.cmake', '.json', '.mydaw', '.gitignore',
                  '.gitattributes', '.html', '.svg', '.css', ''

# 1. The repository (what is committed; ThirdParty is checked by its own licenses).
$repoFiles = Get-ChildItem $ProjectDir -Recurse -File -Force | Where-Object {
    $relative = $_.FullName.Substring($ProjectDir.Length + 1)
    $relative -notmatch '^(build|out|\.vs|\.vscode|\.claude|ThirdParty)\\' -and
    $textExtensions -contains $_.Extension.ToLowerInvariant()
}
foreach ($file in $repoFiles) {
    $found = Find-InLines (Get-Content $file.FullName -Encoding UTF8)
    if ($found) { Report $file.FullName.Substring($ProjectDir.Length + 1) $found }
}

# 2. What is distributed.
if ($Stage) {
    if (-not (Test-Path $Stage)) {
        Report 'missing' @($Stage)
    }
    else {
        $librarySources = if (Test-Path $LibrarySource) {
            Get-ChildItem $LibrarySource -Recurse -File -Include *.cpp, *.h, *.c, *.mm
        }
        foreach ($file in Get-ChildItem $Stage -Recurse -File) {
            $name = $file.FullName.Substring($Stage.Length + 1)
            # The manual PDFs are printed from docs\manual\*.html, checked in 1; their compressed
            # streams only give chance matches.
            if ($file.Extension -ieq '.pdf') { continue }
            if ($textExtensions -contains $file.Extension.ToLowerInvariant()) {
                $found = Find-InLines (Get-Content $file.FullName -Encoding UTF8)
                if ($found) { Report $name $found }
                continue
            }
            $found = Find-InLines (Get-BinaryStrings $file.FullName) | Sort-Object -Unique
            $own = @()
            foreach ($text in $found) {
                $literal = '"' + $text + '"'
                if ($librarySources -and ($librarySources | Select-String -SimpleMatch -Pattern $literal -List | Select-Object -First 1)) {
                    Write-Host "check-public: ${name}: from JUCE (not counted): $text"
                }
                else {
                    $own += $text
                }
            }
            if ($own) { Report $name $own }
        }
    }
}

if ($script:status -eq 0) { Write-Host 'check-public: OK' }
exit $script:status


<#
.SYNOPSIS
    操作マニュアルの PDF（docs\manual\OperationManual_jp.pdf・OperationManual_en.pdf）を作る。

.DESCRIPTION
    同じフォルダーの HTML を、Microsoft Edge のヘッドレスモードで PDF に印刷する。
    マニュアルを直したら実行し、PDF も HTML と一緒にコミットする。
    scripts/make-installer.ps1 が PDF をインストーラーに入れ、MyDAW の F1（ヘルプ → MyDAW ヘルプ）で開く。
    scripts/make-release.ps1 は PDF を Release にも添付する。

.EXAMPLE
    ./scripts/make-manual.ps1
#>

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$manual = Join-Path $root 'docs\manual'

$edge = @(
    (Join-Path ${env:ProgramFiles(x86)} 'Microsoft\Edge\Application\msedge.exe'),
    (Join-Path $env:ProgramFiles 'Microsoft\Edge\Application\msedge.exe')
) | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $edge) { throw 'Microsoft Edge (msedge.exe) was not found.' }

# A profile of its own, so a running Edge is not disturbed and this one exits.
$profileDir = Join-Path $env:TEMP ('mydaw-manual-edge-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $profileDir | Out-Null
try {
    foreach ($lang in 'jp', 'en') {
        $html = Join-Path $manual "OperationManual_$lang.html"
        $pdf = Join-Path $manual "OperationManual_$lang.pdf"
        if (-not (Test-Path $html)) { throw "Not found: $html" }
        if (Test-Path $pdf) { Remove-Item $pdf }
        $url = ([System.Uri] $html).AbsoluteUri
        $arguments = @('--headless=new', '--disable-gpu', '--no-first-run', '--no-pdf-header-footer',
                       "--user-data-dir=`"$profileDir`"", "--print-to-pdf=`"$pdf`"", $url)
        $process = Start-Process -FilePath $edge -ArgumentList $arguments -PassThru -WindowStyle Hidden
        if (-not $process.WaitForExit(120000)) {
            Stop-Process -Id $process.Id -Force
            throw "Edge did not finish $html in time."
        }
        # Edge can return before the file is complete; wait until it is there and stops growing.
        $deadline = (Get-Date).AddSeconds(30)
        $lastSize = -1
        while ((Get-Date) -lt $deadline) {
            if (Test-Path $pdf) {
                $size = (Get-Item $pdf).Length
                if ($size -gt 0 -and $size -eq $lastSize) { break }
                $lastSize = $size
            }
            Start-Sleep -Milliseconds 500
        }
        if (-not (Test-Path $pdf) -or (Get-Item $pdf).Length -eq 0) { throw "No PDF was made from $html." }
        '{0}  {1:N0} bytes' -f $pdf, (Get-Item $pdf).Length
    }
}
finally {
    Remove-Item -Recurse -Force $profileDir -ErrorAction SilentlyContinue
}

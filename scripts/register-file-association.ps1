<#
.SYNOPSIS
    .mydaw ファイルを MyDAW for Windows に関連付ける（このユーザーだけ。管理者権限は不要）。

.DESCRIPTION
    エクスプローラーで .mydaw をダブルクリックすると MyDAW.exe が開くようにする。
    HKEY_CURRENT_USER\Software\Classes に書き込む。インストーラー（フェーズ 9）ができるまでの開発用。
    -Remove で関連付けを消す。

.EXAMPLE
    ./scripts/register-file-association.ps1
    ./scripts/register-file-association.ps1 -Exe 'C:\Program Files\MyDAW\MyDAW.exe'
    ./scripts/register-file-association.ps1 -Remove
#>
param(
    [string]$Exe = (Join-Path $env:LOCALAPPDATA 'MyDAW-Windows\build\MyDAW_artefacts\Release\MyDAW.exe'),
    [switch]$Remove
)

$ErrorActionPreference = 'Stop'
$classes = 'HKCU:\Software\Classes'
$progId = 'MyDAW.Project'

if ($Remove) {
    foreach ($key in "$classes\.mydaw", "$classes\$progId") {
        if (Test-Path $key) { Remove-Item $key -Recurse -Force -Confirm:$false }
    }
    Write-Host '関連付けを削除しました。'
}
else {
    if (-not (Test-Path $Exe)) { throw "MyDAW.exe が見つかりません: $Exe" }
    New-Item -Path "$classes\.mydaw" -Force | Out-Null
    Set-ItemProperty -Path "$classes\.mydaw" -Name '(default)' -Value $progId
    New-Item -Path "$classes\$progId\DefaultIcon" -Force | Out-Null
    Set-ItemProperty -Path "$classes\$progId" -Name '(default)' -Value 'MyDAW Project'
    Set-ItemProperty -Path "$classes\$progId\DefaultIcon" -Name '(default)' -Value "`"$Exe`",0"
    New-Item -Path "$classes\$progId\shell\open\command" -Force | Out-Null
    Set-ItemProperty -Path "$classes\$progId\shell\open\command" -Name '(default)' -Value "`"$Exe`" `"%1`""
    Write-Host "関連付けました: .mydaw -> $Exe"
}

# エクスプローラーに変更を知らせる（SHCNE_ASSOCCHANGED）
Add-Type -Namespace MyDAW -Name Shell -MemberDefinition '[DllImport("shell32.dll")] public static extern void SHChangeNotify(int e, uint f, System.IntPtr a, System.IntPtr b);'
[MyDAW.Shell]::SHChangeNotify(0x08000000, 0, [IntPtr]::Zero, [IntPtr]::Zero)
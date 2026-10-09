param([string]$Device = '0', [string]$Parent = 's10001', [string]$Script = '', [switch]$DryRun)
$ErrorActionPreference = 'Stop'
$sender = Join-Path $PSScriptRoot '../mtp-sender/dist/mtp-send.exe'
$executable = Join-Path $PSScriptRoot 'generated/TftpServer.exe'
if (-not (Test-Path -LiteralPath $sender)) { $sender = Join-Path $PSScriptRoot 'mtp-send.exe' }
if (-not (Test-Path -LiteralPath $executable)) { $executable = Join-Path $PSScriptRoot 'TftpServer.exe' }
foreach ($requiredFile in @($sender,$executable)) {
    if (-not (Test-Path -LiteralPath $requiredFile -PathType Leaf)) { throw "Missing file: $requiredFile" }
}
# A plain 'send' stages the firmware object but never fires vendor opcode
# 0x9204, so the file is not committed into \Hard Disk2\firmware. The only
# path in mtp-send that finalizes is send-cescript, which also re-sends the
# boot CEScript. The default script below keeps the existing boot app
# (KeyFiler); pass -Script to reuse a different CEScript unchanged.
if (-not $Script) {
    $Script = Join-Path (Split-Path -Parent $executable) 'CEScript'
    if (-not (Test-Path -LiteralPath $Script)) {
        [System.IO.File]::WriteAllText($Script, "AC_OFFLINE_FRUP_START`r`napp:\Hard Disk2\firmware\KeyFiler.exe`r`n", [System.Text.Encoding]::ASCII)
    }
}
$transferArgs = @('send-cescript','--device',$Device,'--parent',$Parent,
    '--exe',$executable,'--name','TftpServer.exe','--script',$Script,
    '--log',(Join-Path (Split-Path -Parent $executable) 'deploy.jsonl'))
if ($DryRun) { $transferArgs += '--dry-run' }
& $sender @transferArgs
if ($LASTEXITCODE -ne 0) { throw 'Transfer failed or uncertain; inspect before retrying.' }
if (-not $DryRun) { Write-Host 'Launch TftpServer.exe from KeyFiler (\Hard Disk2\firmware). Do not put it in CEScript.' }

param([string]$Device = '0', [string]$Parent = 's10001', [switch]$DryRun)
$ErrorActionPreference = 'Stop'
$sender = Join-Path $PSScriptRoot '../mtp-sender/dist/mtp-send.exe'
$executable = Join-Path $PSScriptRoot 'generated/DiskDump.exe'
$scriptFile = Join-Path $PSScriptRoot 'generated/CEScript'
if (-not (Test-Path -LiteralPath $sender)) { $sender = Join-Path $PSScriptRoot 'mtp-send.exe' }
if (-not (Test-Path -LiteralPath $executable)) { $executable = Join-Path $PSScriptRoot 'DiskDump.exe' }
if (-not (Test-Path -LiteralPath $scriptFile)) { $scriptFile = Join-Path $PSScriptRoot 'CEScript' }
foreach ($requiredFile in @($sender,$executable,$scriptFile)) {
    if (-not (Test-Path -LiteralPath $requiredFile -PathType Leaf)) { throw "Missing file: $requiredFile" }
}
$transferArgs = @('send-cescript','--device',$Device,'--parent',$Parent,
    '--exe',$executable,'--name','DiskDump.exe','--script',$scriptFile,
    '--log',(Join-Path (Split-Path -Parent $executable) 'deploy.jsonl'))
if ($DryRun) { $transferArgs += '--dry-run' }
& $sender @transferArgs
if ($LASTEXITCODE -ne 0) { throw 'Transfer failed or uncertain; inspect before retrying.' }
if (-not $DryRun) { Write-Host 'USBを外して再起動させ、DiskDumpが\Hard Disk2\apps\DiskDumpへコピーするのを待ってください。その後USBを再接続し、mtp-send downloadでmanifest.txtとnk.binを取得してください。' }

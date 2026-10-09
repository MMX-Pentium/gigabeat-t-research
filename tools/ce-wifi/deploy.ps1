param([string]$Device = '0', [string]$Parent = 's10001', [switch]$DryRun)
$ErrorActionPreference = 'Stop'
$sender = Join-Path $PSScriptRoot '../mtp-sender/dist/mtp-send.exe'
$executable = Join-Path $PSScriptRoot 'generated/WiFiHold.exe'
if (-not (Test-Path -LiteralPath $sender)) { $sender = Join-Path $PSScriptRoot 'mtp-send.exe' }
if (-not (Test-Path -LiteralPath $executable)) { $executable = Join-Path $PSScriptRoot 'WiFiHold.exe' }
foreach ($requiredFile in @($sender,$executable)) {
    if (-not (Test-Path -LiteralPath $requiredFile -PathType Leaf)) { throw "Missing file: $requiredFile" }
}
$transferArgs = @('send','--device',$Device,'--parent',$Parent,
    '--file',$executable,'--name','WiFiHold.exe','--format','firmware',
    '--log',(Join-Path (Split-Path -Parent $executable) 'deploy.jsonl'))
if ($DryRun) { $transferArgs += '--dry-run' }
& $sender @transferArgs
if ($LASTEXITCODE -ne 0) { throw 'Transfer failed or uncertain; inspect before retrying.' }
if (-not $DryRun) { Write-Host 'Launch WiFiHold.exe from KeyFiler. Back hides the monitor; Play exits it.' }

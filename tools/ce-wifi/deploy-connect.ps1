param([string]$Device = '0', [string]$Parent = 's10001', [switch]$DryRun)
$ErrorActionPreference = 'Stop'
$sender = Join-Path $PSScriptRoot '../mtp-sender/dist/mtp-send.exe'
$executable = Join-Path $PSScriptRoot 'generated/WiFiConnect.exe'
if (-not (Test-Path -LiteralPath $sender)) { $sender = Join-Path $PSScriptRoot 'mtp-send.exe' }
if (-not (Test-Path -LiteralPath $executable)) { $executable = Join-Path $PSScriptRoot 'WiFiConnect.exe' }
foreach ($requiredFile in @($sender,$executable)) {
    if (-not (Test-Path -LiteralPath $requiredFile -PathType Leaf)) { throw "Missing file: $requiredFile" }
}
$transferArgs = @('send','--device',$Device,'--parent',$Parent,
    '--file',$executable,'--name','WiFiConnect.exe','--format','firmware',
    '--log',(Join-Path (Split-Path -Parent $executable) 'deploy-connect.jsonl'))
if ($DryRun) { $transferArgs += '--dry-run' }
& $sender @transferArgs
if ($LASTEXITCODE -ne 0) { throw 'Transfer failed or uncertain; inspect before retrying.' }
if (-not $DryRun) { Write-Host 'Launch WiFiConnect.exe from KeyFiler. Do not put it directly in CEScript.' }

param([string]$Device = '0', [string]$Parent = 's10001', [switch]$DryRun)
$ErrorActionPreference = 'Stop'
$sender = Join-Path $PSScriptRoot '../mtp-sender/dist/mtp-send.exe'
if (-not (Test-Path -LiteralPath $sender)) { $sender = Join-Path $PSScriptRoot 'mtp-send.exe' }
$exportFile = Join-Path $PSScriptRoot 'generated/MtpExport.exe'
$compatFile = Join-Path $PSScriptRoot '../ce-compat/generated/CompatInfo.exe'
if (-not (Test-Path -LiteralPath $exportFile)) { $exportFile = Join-Path $PSScriptRoot 'MtpExport.exe' }
if (-not (Test-Path -LiteralPath $compatFile)) { $compatFile = Join-Path $PSScriptRoot 'CompatInfo.exe' }
foreach ($requiredFile in @($sender,$exportFile,$compatFile)) {
    if (-not (Test-Path -LiteralPath $requiredFile -PathType Leaf)) { throw "Missing file: $requiredFile" }
}
foreach ($binaryFile in @($exportFile,$compatFile)) {
    $transferArgs = @('send','--device',$Device,'--parent',$Parent,'--file',$binaryFile,
        '--name',(Split-Path -Leaf $binaryFile),'--format','firmware',
        '--log',(Join-Path (Split-Path -Parent $binaryFile) 'deploy.jsonl'))
    if ($DryRun) { $transferArgs += '--dry-run' }
    & $sender @transferArgs
    if ($LASTEXITCODE -ne 0) { throw 'Transfer failed or uncertain; inspect before retrying.' }
}
if (-not $DryRun) { Write-Host 'Launch MtpExport.exe from KeyFiler. Start with nk.bin only. CEScript is unchanged.' }

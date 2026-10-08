param([string]$Device = '0', [string]$Parent = 's10001', [switch]$DryRun)
$ErrorActionPreference = 'Stop'
$sender = Join-Path $PSScriptRoot '../mtp-sender/dist/mtp-send.exe'
$executable = Join-Path $PSScriptRoot 'generated/KeyFiler.exe'
$scriptFile = Join-Path $PSScriptRoot 'generated/CEScript'
if (-not (Test-Path -LiteralPath $sender)) { $sender = Join-Path $PSScriptRoot 'mtp-send.exe' }
if (-not (Test-Path -LiteralPath $executable)) { $executable = Join-Path $PSScriptRoot 'KeyFiler.exe' }
if (-not (Test-Path -LiteralPath $scriptFile)) { $scriptFile = Join-Path $PSScriptRoot 'CEScript' }
foreach ($requiredFile in @($sender,$executable,$scriptFile)) {
    if (-not (Test-Path -LiteralPath $requiredFile -PathType Leaf)) { throw "Missing file: $requiredFile" }
}
$transferArgs = @('send-cescript','--device',$Device,'--parent',$Parent,
    '--exe',$executable,'--name','KeyFiler.exe','--script',$scriptFile,
    '--log',(Join-Path (Split-Path -Parent $executable) 'deploy.jsonl'))
if ($DryRun) { $transferArgs += '--dry-run' }
& $sender @transferArgs
if ($LASTEXITCODE -ne 0) { throw 'Transfer failed or uncertain; inspect before retrying.' }
if (-not $DryRun) { Write-Host 'USBを外し、再起動後のファイラー表示を確認してください。自動再起動しなければ通常の方法で再起動してください。' }

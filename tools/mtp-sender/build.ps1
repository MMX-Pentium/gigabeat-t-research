param([switch]$Debug, [switch]$Test)
$ErrorActionPreference = 'Stop'
$project = $PSScriptRoot
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path -LiteralPath $vswhere)) { throw 'Visual Studio C++ Build Tools が必要です。' }
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'Visual Studio C++ コンパイラーが見つかりません。' }
$vcRoot = Join-Path $vs 'VC\Tools\MSVC'
$vc = Get-ChildItem -LiteralPath $vcRoot -Directory | Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1
$sdkRoot = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10'
$sdk = Get-ChildItem -LiteralPath (Join-Path $sdkRoot 'Include') -Directory | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'um\PortableDeviceApi.h') } | Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1
if (-not $sdk) { throw 'Windows 10/11 SDK が必要です。' }
$compiler = Join-Path $vc.FullName 'bin\Hostx64\x64\cl.exe'
$dist = Join-Path $project 'dist'
$build = Join-Path $project 'build'
New-Item -ItemType Directory -Force $dist, $build | Out-Null
$argsForCompiler = @('/nologo','/std:c++17','/EHsc','/W4','/utf-8','/MT','/DUNICODE','/D_UNICODE')
if ($Debug) { $argsForCompiler += @('/Od','/Zi',"/Fd$build\mtp-send.pdb") } else { $argsForCompiler += '/O2' }
$argsForCompiler += @("/I$($vc.FullName)\include", "/I$($sdk.FullName)\um", "/I$($sdk.FullName)\shared", "/I$($sdk.FullName)\ucrt", "/I$($sdk.FullName)\winrt")
$argsForCompiler += @("$project\main.cpp", "/Fo$build\mtp-send.obj", "/Fe$dist\mtp-send.exe", '/link', '/MACHINE:X64')
$argsForCompiler += @("/LIBPATH:$($vc.FullName)\lib\x64", "/LIBPATH:$sdkRoot\Lib\$($sdk.Name)\um\x64", "/LIBPATH:$sdkRoot\Lib\$($sdk.Name)\ucrt\x64")
$argsForCompiler += @('ole32.lib','PortableDeviceGUIDs.lib','propsys.lib','bcrypt.lib')
& $compiler @argsForCompiler
if ($LASTEXITCODE -ne 0) { throw "Build failed: $LASTEXITCODE" }
Write-Host "Built: $dist\mtp-send.exe"
if ($Test) {
    $testArgs = $argsForCompiler | ForEach-Object {
        if ($_ -eq "$project\main.cpp") { "$project\transfer-tests.cpp" }
        elseif ($_ -eq "/Fo$build\mtp-send.obj") { "/Fo$build\transfer-tests.obj" }
        elseif ($_ -eq "/Fe$dist\mtp-send.exe") { "/Fe$build\transfer-tests.exe" }
        else { $_ }
    }
    & $compiler @testArgs
    if ($LASTEXITCODE -ne 0) { throw 'Transfer tests build failed' }
    & "$build\transfer-tests.exe"
    if ($LASTEXITCODE -ne 0) { throw 'Transfer tests failed' }
}

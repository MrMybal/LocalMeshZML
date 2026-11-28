param(
    [string]$CyUI = '', [string]$CyToolsCore = '', [string]$CyMCPSDK = '',
    [string]$SDLSource = '', [string]$CurlDirectory = '', [string]$ZmlHost = '',
    [string]$Configuration = 'Release', [switch]$RunTests
)
$ErrorActionPreference = 'Stop'
if (!$env:LOCALMESH_BACKGROUND_JOB) {
    $forward = @('-NoProfile', '-File', $PSCommandPath)
    foreach ($entry in $PSBoundParameters.GetEnumerator()) {
        if ($entry.Value -is [Management.Automation.SwitchParameter]) {
            if ($entry.Value.IsPresent) { $forward += '-'+$entry.Key }
        } else { $forward += @('-'+$entry.Key, [string]$entry.Value) }
    }
    & (Join-Path $PSScriptRoot 'Invoke-Limited.ps1') -Executable (Get-Process -Id $PID).Path @forward
    exit $LASTEXITCODE
}
$toolRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
$projectParent = Split-Path -Parent $toolRoot
if (!$CyUI) { $CyUI = Join-Path $projectParent 'CyImgui_Interface' }
if (!$CyToolsCore) { $CyToolsCore = Join-Path $projectParent 'CyToolsCore' }
if (!$CyMCPSDK) { $CyMCPSDK = Join-Path $projectParent 'CyMCPSDK' }
if (!$ZmlHost) { $ZmlHost = Join-Path $projectParent 'zml_lib' }
$cmakeCommand = Get-Command cmake -ErrorAction SilentlyContinue
if ($cmakeCommand) { $cmakeExe = $cmakeCommand.Source }
else {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (!(Test-Path -LiteralPath $vswhere)) { throw 'CMake or Visual Studio 2022 is required.' }
    $installation = & $vswhere -latest -products '*' -property installationPath
    $cmakeExe = Join-Path $installation 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
}
$buildDir = Join-Path $toolRoot 'runtime\build'
$options = @('-S', (Join-Path $toolRoot 'app'), '-B', $buildDir, '-G', 'Visual Studio 17 2022', '-A', 'x64',
    "-DCYUI_SOURCE_DIR=$CyUI", "-DCYTOOLS_SOURCE_DIR=$CyToolsCore", "-DCYMCPSDK_SOURCE_DIR=$CyMCPSDK", "-DZML_HOST_SOURCE_DIR=$ZmlHost",
    '-DCYTOOLS_CYMCP_REVISION=35d2d4fd85982d3d0ba278594e85fa37f325b4f2')
if ($SDLSource) { $options += "-DSDL_SOURCE_DIR=$SDLSource" }
if ($CurlDirectory) { $options += "-DCURL_DIR=$CurlDirectory" }
& $cmakeExe @options
if ($LASTEXITCODE) { throw 'CMake configuration failed.' }
$targets = @('LocalMeshZML','LocalMeshZML-cli')
if ($RunTests) { $targets += @('localmesh_tests','localmesh_probe_fixture') }
& $cmakeExe --build $buildDir --config $Configuration --target @targets --parallel 1
if ($LASTEXITCODE) { throw 'Native compilation failed.' }
if ($RunTests) {
    $ctestExe = Join-Path (Split-Path $cmakeExe -Parent) 'ctest.exe'
    & $ctestExe --test-dir $buildDir -C $Configuration --output-on-failure
    if ($LASTEXITCODE) { throw 'Native verification failed.' }
}
Copy-Item -LiteralPath (Join-Path $buildDir 'bin\LocalMeshZML.exe'), (Join-Path $buildDir 'bin\LocalMeshZML-cli.exe'), (Join-Path $buildDir 'bin\cytools_communication.dll'), (Join-Path $buildDir 'bin\SDL3.dll') -Destination $toolRoot -Force
Get-ChildItem -LiteralPath (Join-Path $buildDir 'bin') -Filter '*.dll' -File | Copy-Item -Destination $toolRoot -Force
& (Join-Path $toolRoot 'LocalMeshZML-cli.exe') --manifest | Set-Content -LiteralPath (Join-Path $toolRoot 'app\CyTool.json') -Encoding utf8NoBOM
if ($LASTEXITCODE) {throw 'Native manifest generation failed.'}
Write-Output (Join-Path $toolRoot 'LocalMeshZML.exe')

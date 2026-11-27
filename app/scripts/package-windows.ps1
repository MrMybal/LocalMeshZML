param([string]$OutputDirectory = '', [switch]$WithoutZmlRuntime)
$ErrorActionPreference = 'Stop'
$toolRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
if (!$OutputDirectory) { $OutputDirectory = Join-Path $toolRoot 'runtime\packages' }
$releaseRoot = Join-Path $OutputDirectory ('LocalMeshZML-0.1.0-windows-x64-' + (Get-Date -Format yyyyMMdd-HHmmss))
if (Test-Path -LiteralPath $releaseRoot) { throw 'Package destination already exists.' }
New-Item -ItemType Directory -Path $releaseRoot, (Join-Path $releaseRoot 'app'), (Join-Path $releaseRoot 'data'), (Join-Path $releaseRoot 'runtime') | Out-Null
foreach ($file in @('LocalMeshZML.exe', 'LocalMeshZML-cli.exe', 'cytools_communication.dll', 'SDL3.dll', 'LICENSE', 'LISEZ-MOI.md')) {
    Copy-Item -LiteralPath (Join-Path $toolRoot $file) -Destination $releaseRoot
}
Get-ChildItem -LiteralPath $toolRoot -Filter '*.dll' -File | Copy-Item -Destination $releaseRoot
Copy-Item -LiteralPath (Join-Path $toolRoot 'LICENCES') -Destination $releaseRoot -Recurse
foreach ($directory in @('locales','schemas','Docs','model-metadata')) { Copy-Item -LiteralPath (Join-Path $toolRoot "app\$directory") -Destination (Join-Path $releaseRoot 'app') -Recurse }
foreach ($file in @('CMakeLists.txt','runtime-default.json','model-catalog.json','licenses.json','sources.lock.json','CyTool.json')) { Copy-Item -LiteralPath (Join-Path $toolRoot "app\$file") -Destination (Join-Path $releaseRoot 'app') }
if (!$WithoutZmlRuntime) {
    $zml = Join-Path $toolRoot 'runtime\zml'
    if (!(Test-Path -LiteralPath (Join-Path $zml 'bin\trellis2_flow.exe'))) { throw 'Install the native ZML probes first, or explicitly use -WithoutZmlRuntime.' }
    Copy-Item -LiteralPath $zml -Destination (Join-Path $releaseRoot 'runtime') -Recurse
    foreach ($folder in @('runtime\zml\bin','runtime\zml\pjrt')) {
        Get-ChildItem -LiteralPath $toolRoot -File | Where-Object { $_.Name -match '^(msvcp|vcruntime|concrt)140.*\.dll$' } |
            Copy-Item -Destination (Join-Path $releaseRoot $folder)
    }
}
# Weights, settings with external paths, credentials, jobs, Python and build caches are excluded.
$archive = $releaseRoot + '.zip'
Compress-Archive -LiteralPath $releaseRoot -DestinationPath $archive
Get-FileHash -LiteralPath $archive -Algorithm SHA256 | Format-List
Write-Output $archive

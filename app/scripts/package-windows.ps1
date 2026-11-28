param([string]$OutputDirectory='', [string]$BinaryDirectory='', [switch]$WithoutZmlRuntime)
$ErrorActionPreference='Stop'
if (!$env:LOCALMESH_BACKGROUND_JOB) {
    $forward = @('-NoProfile', '-File', $PSCommandPath)
    foreach ($entry in $PSBoundParameters.GetEnumerator()) {
        if ($entry.Value -is [switch]) { if ($entry.Value) { $forward += '-'+$entry.Key } }
        else { $forward += @('-'+$entry.Key, [string]$entry.Value) }
    }
    & (Join-Path $PSScriptRoot 'Invoke-Limited.ps1') -Executable (Get-Process -Id $PID).Path @forward
    exit $LASTEXITCODE
}
$toolRoot=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
if (!$OutputDirectory) { $OutputDirectory=Join-Path $toolRoot 'runtime\packages' }
if (!$BinaryDirectory) {
    $built=Join-Path $toolRoot 'runtime\build\bin'
    $BinaryDirectory=if (Test-Path -LiteralPath (Join-Path $built 'LocalMeshZML-cli.exe')) {$built} else {$toolRoot}
}
$releaseRoot=Join-Path $OutputDirectory ('LocalMeshZML-0.1.0-windows-x64-'+(Get-Date -Format yyyyMMdd-HHmmss))
if (Test-Path -LiteralPath $releaseRoot) {throw 'Package destination already exists.'}
New-Item -ItemType Directory -Path $releaseRoot,(Join-Path $releaseRoot 'data'),(Join-Path $releaseRoot 'runtime') | Out-Null
foreach ($file in @('LocalMeshZML.exe','LocalMeshZML-cli.exe')) {Copy-Item -LiteralPath (Join-Path $BinaryDirectory $file) -Destination $releaseRoot}
Get-ChildItem -LiteralPath $BinaryDirectory -Filter '*.dll' -File | Copy-Item -Destination $releaseRoot
foreach ($file in @('LICENSE','LISEZ-MOI.md','README.md','Lancer.cmd')) {Copy-Item -LiteralPath (Join-Path $toolRoot $file) -Destination $releaseRoot}
# Native source is small and makes the exact delivered application reviewable/rebuildable.
Copy-Item -LiteralPath (Join-Path $toolRoot 'app'),(Join-Path $toolRoot 'LICENCES') -Destination $releaseRoot -Recurse
if (!$WithoutZmlRuntime) {
    $zml=Join-Path $toolRoot 'runtime\zml'
    if (!(Test-Path -LiteralPath (Join-Path $zml 'bin\trellis2_flow.exe'))) {throw 'Install native ZML probes first, or explicitly use -WithoutZmlRuntime.'}
    Copy-Item -LiteralPath $zml -Destination (Join-Path $releaseRoot 'runtime') -Recurse
    foreach ($folder in @('runtime\zml\bin','runtime\zml\pjrt')) {
        Get-ChildItem -LiteralPath $BinaryDirectory -File | Where-Object {$_.Name -match '^(msvcp|vcruntime|concrt)140.*\.dll$'} |
            Copy-Item -Destination (Join-Path $releaseRoot $folder) -Force
    }
}
# Checkpoints, machine settings, credentials, jobs, Python, test executables and build caches are excluded.
& (Join-Path $releaseRoot 'LocalMeshZML-cli.exe') --manifest | Set-Content -LiteralPath (Join-Path $releaseRoot 'app\CyTool.json') -Encoding utf8NoBOM
if ($LASTEXITCODE) {throw 'Native package manifest generation failed.'}
$archive=$releaseRoot+'.zip'
Compress-Archive -LiteralPath $releaseRoot -DestinationPath $archive
$hash=Get-FileHash -LiteralPath $archive -Algorithm SHA256
($hash.Hash.ToLowerInvariant()+'  '+[IO.Path]::GetFileName($archive)) | Set-Content -LiteralPath ($archive+'.sha256') -Encoding utf8NoBOM
$hash | Format-List
Write-Output $archive

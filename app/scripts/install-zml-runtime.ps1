param([string]$ZmlLib='', [string]$ZmlWin='', [string]$Linker='')
$ErrorActionPreference='Stop'
$toolRoot=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
$parent=Split-Path -Parent $toolRoot
if (!$ZmlLib) { $ZmlLib=Join-Path $parent 'zml_lib' }
if (!$ZmlWin) { $ZmlWin=Join-Path $parent 'zml_win' }
if (!$Linker) { $Linker=Join-Path $env:ProgramFiles 'LLVM\bin\ld.lld.exe' }
$destination=Join-Path $toolRoot 'runtime\zml'
New-Item -ItemType Directory -Path (Join-Path $destination 'bin'),(Join-Path $destination 'pjrt') -Force | Out-Null
$sources=@{}
foreach ($stage in @(@('birefnet','birefnet_probe'),@('dinov3','dinov3_condition'),@('trellis','trellis_structure'),@('trellis2','trellis2_flow'),@('trellis2_vae','trellis2_vae_probe'))) {
    $sources['bin\'+$stage[1]+'.exe']=Join-Path $ZmlLib ('validation-output\bin\libraries\'+$stage[0]+'\'+$stage[1]+'.exe')
}
$sources['pjrt\pjrt_cpu.dll']=Join-Path $ZmlWin 'bazel-win-tools\pjrt-cpu\pjrt_cpu.dll'
$sources['pjrt\IREECompiler.dll']=Join-Path $ZmlWin 'bazel-win-tools\iree-wheel\iree\compiler\_mlir_libs\IREECompiler.dll'
foreach ($backend in @('cuda','rocm','vulkan')) {
    $name='iree_pjrt_'+$backend+'_dylib.dll'
    $sources['pjrt\'+$name]=Join-Path $ZmlWin ('bazel-win-tools\iree-build\python\iree\_pjrt_libs\'+$backend+'\'+$name)
}
$sources['pjrt\ld.lld.exe']=$Linker
# Check every source before modifying the installation.
foreach ($source in $sources.Values) { if (!(Test-Path -LiteralPath $source -PathType Leaf)) {throw "Missing native artifact: $source"} }
$entries=@()
foreach ($relative in $sources.Keys | Sort-Object) {
    $target=Join-Path $destination $relative
    $sourceHash=(Get-FileHash -LiteralPath $sources[$relative] -Algorithm SHA256).Hash
    if (!(Test-Path -LiteralPath $target) -or (Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash -ne $sourceHash) {
        Copy-Item -LiteralPath $sources[$relative] -Destination $target -Force
    }
    $entries+=@{path=$relative.Replace('\','/');size=(Get-Item -LiteralPath $target).Length;sha256=(Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash.ToLowerInvariant()}
}
foreach ($folder in @('bin','pjrt')) {
    Get-ChildItem -LiteralPath $toolRoot -File | Where-Object {$_.Name -match '^(msvcp|vcruntime|concrt)140.*\.dll$'} |
        Copy-Item -Destination (Join-Path $destination $folder) -Force
}
@{format='localmesh-zml-native-bundle';schemaVersion=1;platform='windows-x64';files=$entries} |
    ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path $destination 'manifest.json') -Encoding utf8
Write-Output "Installed $($entries.Count) native ZML artifacts in $destination"

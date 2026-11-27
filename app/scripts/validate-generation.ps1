param([Parameter(Mandatory=$true)][string]$Image,[string]$Tier='draft',[int]$Seed=42)
$ErrorActionPreference='Stop'
$toolRoot=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
New-Item -ItemType Directory -Path (Join-Path $toolRoot 'data\reports') -Force | Out-Null
$executable=Join-Path $toolRoot 'LocalMeshZML-cli.exe'
if (!(Test-Path -LiteralPath $executable)) { $executable=Join-Path $toolRoot 'runtime\build\bin\LocalMeshZML-cli.exe' }
$start=[Diagnostics.ProcessStartInfo]::new()
$start.FileName=$executable
foreach ($argument in @('--root',$toolRoot,'--cli','stdio')) { $start.ArgumentList.Add($argument) }
$start.UseShellExecute=$false
$start.CreateNoWindow=$true
$start.RedirectStandardInput=$true
$start.RedirectStandardOutput=$true
$start.RedirectStandardError=$true
$process=[Diagnostics.Process]::Start($start)
$stderr=$process.StandardError.ReadToEndAsync()
$script:sequence=0
function Invoke-NativeRequest([string]$Method,[hashtable]$Parameters) {
    $script:sequence++
    $request=@{protocolVersion='1.0';id=$script:sequence;method=$Method;params=$Parameters} | ConvertTo-Json -Depth 15 -Compress
    $process.StandardInput.WriteLine($request)
    $process.StandardInput.Flush()
    $line=$process.StandardOutput.ReadLine()
    if ($null -eq $line) { throw "Native host closed: $($stderr.GetAwaiter().GetResult())" }
    $reply=$line | ConvertFrom-Json
    if ($reply.error) { throw "$($reply.error.code): $($reply.error.message)" }
    return $reply.result
}
try {
    # An explicitly retained local validation session keeps diagnostics after an inference failure.
    $session=Invoke-NativeRequest 'CreateSession' @{temporary=$false}
    $parameters=@{image=[IO.Path]::GetFullPath($Image);tier=$Tier;seed=$Seed;export_quads=$true}
    $job=Invoke-NativeRequest 'SubmitJob' @{sessionId=$session.sessionId;operationId='generate';parameters=$parameters;executionTimeout=86400}
    $lastStep=''
    while ($job.state -notin @('Completed','Failed','Cancelled')) {
        Start-Sleep -Milliseconds 300
        $job=Invoke-NativeRequest 'GetJob' @{jobId=$job.jobId}
        if ($job.progress.currentStep -ne $lastStep) { $lastStep=$job.progress.currentStep; Write-Output "$($job.progress.percent)% $lastStep" }
    }
    $report=Join-Path $toolRoot ('data\reports\generation-'+$job.jobId+'.json')
    $job | ConvertTo-Json -Depth 20 | Set-Content -LiteralPath $report -Encoding utf8
    Write-Output "Job: $($job.jobId); state: $($job.state); workspace: $($job.workspace)"
    if ($job.state -ne 'Completed') { throw "$($job.error.code): $($job.error.message)" }
    $exported=Invoke-NativeRequest 'ExportJob' @{jobId=$job.jobId;destination=(Join-Path $toolRoot 'data\validation-results')}
    $exported | ConvertTo-Json -Depth 20 | Set-Content -LiteralPath (Join-Path $toolRoot 'data\reports\latest-real-generation.json') -Encoding utf8
    Write-Output "GLB: $($exported.outputs.mesh_file); faces: $($exported.outputs.faces)"
    Invoke-NativeRequest 'CloseSession' @{sessionId=$session.sessionId} | Out-Null
} finally {
    $process.StandardInput.Close()
    if (!$process.WaitForExit(30000)) { $process.Kill($true); $process.WaitForExit() }
    $process.Dispose()
}

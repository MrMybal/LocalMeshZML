param([Parameter(Mandatory=$true)][string]$Executable,[Parameter(ValueFromRemainingArguments=$true)][string[]]$Arguments)
$ErrorActionPreference='Stop'
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class LocalMeshBudget {
 public static IntPtr LifetimeHandle;
 [StructLayout(LayoutKind.Sequential)] public struct Basic { public long ProcessTime,JobTime; public uint Flags; public UIntPtr MinWorking,MaxWorking; public uint Active; public UIntPtr Affinity; public uint Priority,Scheduling; }
 [StructLayout(LayoutKind.Sequential)] public struct Io { public ulong ReadOp,WriteOp,OtherOp,ReadBytes,WriteBytes,OtherBytes; }
 [StructLayout(LayoutKind.Sequential)] public struct Extended { public Basic Basic; public Io Io; public UIntPtr ProcessMemory,JobMemory,PeakProcess,PeakJob; }
 [StructLayout(LayoutKind.Sequential)] public struct Rate { public uint Flags,Value; }
 [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)] public static extern IntPtr CreateJobObject(IntPtr attributes,string name);
 [DllImport("kernel32.dll",SetLastError=true)] public static extern bool SetInformationJobObject(IntPtr job,int kind,IntPtr data,uint size);
 [DllImport("kernel32.dll",SetLastError=true)] public static extern bool AssignProcessToJobObject(IntPtr job,IntPtr process);
 [DllImport("kernel32.dll",SetLastError=true)] public static extern bool CloseHandle(IntPtr handle);
 public static bool Set<T>(IntPtr job,int kind,T value) where T:struct { int size=Marshal.SizeOf<T>(); IntPtr ptr=Marshal.AllocHGlobal(size); try { Marshal.StructureToPtr(value,ptr,false); return SetInformationJobObject(job,kind,ptr,(uint)size); } finally { Marshal.FreeHGlobal(ptr); } }
}
'@
$self=[Diagnostics.Process]::GetCurrentProcess()
$allowed=[uint64]$self.ProcessorAffinity.ToInt64()
$selected=[uint64]0
$count=0
for ($bit=62; $bit -ge 0 -and $count -lt 2; $bit--) { $value=[uint64]1 -shl $bit; if (($allowed -band $value) -ne 0) {$selected=$selected -bor $value; $count++} }
$name='Local\LocalMeshZML.Background.'+$self.Id
$job=[LocalMeshBudget]::CreateJobObject([IntPtr]::Zero,$name)
$limits=[LocalMeshBudget+Extended]::new()
$basic=[LocalMeshBudget+Basic]::new()
$basic.Flags=0x10 -bor 0x20 -bor 0x200
$basic.Affinity=[UIntPtr]::new($selected)
$basic.Priority=0x4000
$limits.Basic=$basic
$limits.JobMemory=[UIntPtr]::new([uint64](16GB))
$rate=[LocalMeshBudget+Rate]::new(); $rate.Flags=5; $rate.Value=500
if (!$count -or $job -eq [IntPtr]::Zero -or ![LocalMeshBudget]::Set($job,9,$limits) -or ![LocalMeshBudget]::Set($job,15,$rate) -or ![LocalMeshBudget]::AssignProcessToJobObject($job,$self.Handle)) {throw 'Cannot enforce background budget; command was not started.'}
$env:LOCALMESH_BACKGROUND_JOB=$name
$self.PriorityClass=[Diagnostics.ProcessPriorityClass]::BelowNormal
$self.ProcessorAffinity=[IntPtr]::new([long]$selected)
[LocalMeshBudget]::LifetimeHandle=$job
& $Executable @Arguments
$result=$LASTEXITCODE
exit $result

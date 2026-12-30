#requires -Version 7.4
<#
.SYNOPSIS
Exercise the Windows workload harness. Both monitors must be closed.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $OutputDirectory,
    [string] $Exe,
    [switch] $Panel
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$scriptPath = Join-Path $PSScriptRoot 'workload-windows.ps1'
if (Get-Process -Name bwinfo,HWiNFO64 -ErrorAction SilentlyContinue) { throw 'Close both monitors for this test.' }
if ($Panel -and !$Exe) { throw '-Panel requires -Exe.' }

function Invoke-Trial([hashtable] $Options) {
    $path = & $scriptPath @Options -Seconds 2 -WarmupSeconds 1 -OutputDirectory $OutputDirectory
    $json = Get-Content -Raw -LiteralPath $path
    $result = $json | ConvertFrom-Json
    if ($result.status -ne 'complete' -or $result.rawSamples.Count -ne 3 -or
        $result.missedSampleTicks -ne 0 -or $result.elapsedSeconds -lt 1.99) {
        throw "Incomplete or mistimed trial. Review $path"
    }
    if ($json -match '"(pid|processId|gameProcessId|path|hostname|userName|windowTitle|processName)"\s*:') {
        throw 'Unexpected identifier field.'
    }
    return $result
}

foreach ($options in @(
    @{ Application = 'Control'; Workload = 'Compression'; Seconds = 60; WarmupSeconds = 1 }
    @{ Application = 'Control'; Workload = 'Game' }
    @{ Application = 'Control'; ProcessId = $PID }
    @{ Application = 'HWiNFO64'; Exe = 'bwinfo.exe' }
)) {
    $rejected = $false
    try { $null = & $scriptPath @options -OutputDirectory $OutputDirectory }
    catch { $rejected = $true }
    if (!$rejected) { throw 'Expected invalid parameters to fail.' }
}

foreach ($kind in 'Compression','Render') {
    $row = Invoke-Trial @{ Application = 'Control'; Workload = $kind }
    if ($null -ne $row.monitor -or $null -ne $row.game -or $row.work.completed -le 0 -or
        $row.work.unitsPerSecond -ne ($row.work.completed / 2) -or $row.work.unitDurationMs.p95 -le 0) {
        throw "Invalid $kind control result."
    }
    if ($kind -eq 'Render' -and ($row.work.missedFrameSlots -lt 0 -or
        $row.work.completed + $row.work.missedFrameSlots -ne 120)) { throw 'Frame counts did not reconcile.' }
}

if ($Exe) {
    $row = Invoke-Trial @{ Application = 'bwinfo'; Workload = 'Idle'; Exe = $Exe; Panel = $Panel }
    if ($row.executableSha256 -ne (Get-FileHash -LiteralPath $Exe).Hash -or
        $null -ne $row.work -or $row.monitor.meanCpuOneCorePercent -lt 0) { throw 'Invalid BWinfo result.' }
    foreach ($field in 'workingSetBytes','privateBytes') {
        $memory = $row.monitor.$field
        if ($memory.median -le 0 -or $memory.first -ne $row.rawSamples[0].monitor.$field -or
            $memory.last -ne $row.rawSamples[-1].monitor.$field -or
            $memory.last - $memory.first -ne $memory.deltaBytes) { throw "Invalid $field summary." }
    }
    if (Get-Process -Name bwinfo -ErrorAction SilentlyContinue) { throw 'BWinfo is still open.' }
}
Write-Host "Workload smoke tests passed. JSON files retained in $OutputDirectory."

#requires -Version 5.1
<#
.SYNOPSIS
Time BWinfo startup and sample idle CPU and memory. HWiNFO mode attaches
to a running Sensors-only window. No hardware report or identifiers are saved.
#>
[CmdletBinding()]
param(
    [ValidateSet('Both','Dashboard','Panel','HWiNFO','Default')]
    [string] $Mode = 'Both',
    [string] $Exe = (Join-Path $PSScriptRoot '..\bwinfo.exe'),
    [ValidateRange(1,10)] [int] $Launches = 3,
    [ValidateRange(1,3600)] [int] $Seconds = 60,
    [ValidateRange(0,120)] [int] $WarmupSeconds = 15,
    [string] $OutputDirectory = '.',
    [switch] $RequireReady
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
if ($env:OS -ne 'Windows_NT') { throw 'Run this benchmark on Windows.' }
$directory = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDirectory)
$null = [IO.Directory]::CreateDirectory($directory)
$stamp = [DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss-fff')
$compare = Join-Path $PSScriptRoot 'compare-windows.ps1'
if (!(Test-Path -LiteralPath $compare)) { throw 'Keep compare-windows.ps1 in the same folder as this script.' }
if (Get-Process -Name bwinfo -ErrorAction SilentlyContinue) { throw 'Exit BWinfo first, including its tray icon.' }
$hw = @(Get-Process -Name HWiNFO64 -ErrorAction SilentlyContinue)
if ($Mode -eq 'HWiNFO') {
    if ($hw.Count -ne 1) { throw 'Start one HWiNFO64 Sensors-only window first. Set polling to 1500 ms.' }
} else {
    if ($hw.Count) { throw 'Exit HWiNFO64 first, including its tray icon, to avoid importing its sensors.' }
    $Exe = (Get-Item -LiteralPath $Exe).FullName
    if ([IO.Path]::GetFileName($Exe) -ne 'bwinfo.exe') { throw 'Use a file named bwinfo.exe in its own folder.' }
}

function Read-PrivateWorkingSet([int] $TargetId) {
    # This is the resident private subset. Private bytes include non-resident commit.
    try {
        $sample = Get-CimInstance Win32_PerfFormattedData_PerfProc_Process -Filter "IDProcess=$TargetId" -ErrorAction Stop
        if ($sample -and $sample.WorkingSetPrivate -gt 0) { return [long]$sample.WorkingSetPrivate }
    } catch { Write-Verbose "Private working set unavailable: $_" }
    return $null
}

function Measure-View([string] $View) {
    $attach = $View -eq 'HWiNFO'
    $app = if ($attach) { 'HWiNFO64' } else { 'bwinfo' }
    $count = if ($attach) { 1 } else { $Launches }
    $actual = $View
    $times = [Collections.Generic.List[object]]::new()
    for ($trial = 1; $trial -le $count; $trial++) {
        $child = $null
        $ready = $first = $counters = $null
        $started = $false
        try {
            if ($attach) {
                $child = $hw[0]
            } else {
                Write-Host "$View launch $trial of $count"
                $name = 'Local\BWinfoReady-' + [guid]::NewGuid().ToString('N')
                $ready = [Threading.EventWaitHandle]::new($false, [Threading.EventResetMode]::ManualReset, $name)
                $earlyName = 'Local\BWinfoReady-' + [guid]::NewGuid().ToString('N')
                $first = [Threading.EventWaitHandle]::new($false, [Threading.EventResetMode]::ManualReset, $earlyName)
                $counterName = 'Local\BWinfoReady-' + [guid]::NewGuid().ToString('N')
                $counters = [Threading.EventWaitHandle]::new($false, [Threading.EventResetMode]::ManualReset, $counterName)
                $child = [Diagnostics.Process]::new()
                $child.StartInfo.UseShellExecute = $false
                $child.StartInfo.FileName = $Exe
                if ($View -eq 'Panel') { $child.StartInfo.Arguments = '--panel' }
                $child.StartInfo.EnvironmentVariables['BWINFO_READY_EVENT'] = $name
                $child.StartInfo.EnvironmentVariables['BWINFO_FIRST_EVENT'] = $earlyName
                $child.StartInfo.EnvironmentVariables['BWINFO_COUNTERS_EVENT'] = $counterName
                $watch = [Diagnostics.Stopwatch]::StartNew()
                $started = $child.Start()
                if (!$started) { throw 'Could not launch BWinfo.' }
                $windowMs = $null
                $dataMs = $firstMs = $counterMs = $null
                do {
                    if ($counters.WaitOne(0) -and $null -eq $counterMs) { $counterMs = $watch.ElapsedMilliseconds }
                    if ($first.WaitOne(0) -and $null -eq $firstMs) { $firstMs = $watch.ElapsedMilliseconds }
                    if ($ready.WaitOne(0) -and $null -eq $dataMs) { $dataMs = $watch.ElapsedMilliseconds }
                    $child.Refresh()
                    if ($child.HasExited) { throw "BWinfo exited during startup ($($child.ExitCode))." }
                    if ($null -eq $windowMs -and $child.MainWindowHandle -ne [IntPtr]::Zero) {
                        $windowMs = $watch.ElapsedMilliseconds
                    }
                    $counterDone = $null -eq $firstMs -or $null -ne $counterMs -or ($null -ne $dataMs -and $watch.ElapsedMilliseconds - $dataMs -ge 3000)
                    if ($null -ne $windowMs -and (($null -ne $dataMs -and $counterDone) -or (!$RequireReady -and $watch.ElapsedMilliseconds - $windowMs -ge 3000))) { break }
                    if ($watch.Elapsed.TotalSeconds -gt 60) { throw "Timed out waiting for $View." }
                    [Threading.Thread]::Sleep(10)
                } while ($true)
                $actual = if ($child.MainWindowTitle -like '*Sensor panel*') { 'Panel' } else { 'Dashboard' }
                if ($View -ne 'Default' -and $View -ne $actual) { throw "Requested $View but Windows opened $actual. Record that view separately with -Mode $actual." }
                if (!$child.Responding) { throw "$View is unresponsive." }
                $times.Add([pscustomobject]@{ trial = $trial; windowMs = $windowMs; firstDataMs = $firstMs; populatedMs = $dataMs; pdhPrimedMs = $counterMs })
                Write-Host "$actual window observed at $windowMs ms. CPU and RAM (ms): $firstMs. Populated view (ms): $dataMs. Windows counters primed (ms): $counterMs"
            }
            if ($trial -eq $count) {
                Write-Host "Leave $View visible and idle. Warming up for $WarmupSeconds s and measuring for $Seconds s."
                $json = & $compare -Application $app -ProcessId $child.Id -ConfiguredMs 1500 -Seconds $Seconds -WarmupSeconds $WarmupSeconds
                $row = $json | ConvertFrom-Json
                $privateWS = Read-PrivateWorkingSet $child.Id
                $row | Add-Member NoteProperty view $actual
                $row | Add-Member NoteProperty launches ($times.ToArray())
                $row | Add-Member NoteProperty finalPrivateWorkingSetBytes $privateWS
                $out = Join-Path $directory "BWinfo-$View-$stamp.json"
                $row | ConvertTo-Json -Depth 7 | Set-Content -Encoding UTF8 -LiteralPath $out
                Write-Host "Saved $out"
                [pscustomobject]@{
                    View = $actual
                    MedianResidentMiB = [math]::Round($row.workingSetBytes.median / 1MB, 1)
                    MedianPrivateCommitMiB = [math]::Round($row.privateBytes.median / 1MB, 1)
                    FinalPrivateResidentMiB = if ($privateWS) { [math]::Round($privateWS / 1MB, 1) }
                    CpuOneCorePercent = [math]::Round($row.meanCpuOneCorePercent, 2)
                }
            }
        } finally {
            if ($counters) { $counters.Dispose() }
            if ($first) { $first.Dispose() }
            if ($ready) { $ready.Dispose() }
            if (!$attach -and $child) {
                try {
                    if ($started -and !$child.HasExited) {
                        $null = $child.CloseMainWindow()
                        if (!$child.WaitForExit(10000)) { throw 'Close the benchmark window manually. It did not respond to a normal close.' }
                        if ($child.ExitCode -ne 0) { throw "Unexpected exit status $($child.ExitCode)." }
                    }
                } finally { $child.Dispose() }
            }
        }
    }
}

if ($Mode -eq 'Both') { Measure-View Dashboard; Measure-View Panel }
else { Measure-View $Mode }

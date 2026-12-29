#requires -Version 7.4
<#
.SYNOPSIS
Run a short single-worker CPU and memory check while recording bwinfo samples.
.DESCRIPTION
Use a trusted packaged executable. See docs/stability.md for limits and replay.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [Alias('Bhwinfo')]
    [string]$BWinfo,
    [Parameter(Mandatory)]
    [string]$OutputDirectory,
    [ValidateRange(1, 60)]
    [int]$Seconds = 10,
    [ValidateRange(2, 64)]
    [int]$MemoryMiB = 16,
    [ValidateRange(40, 90)]
    [int]$StopC = 80,
    [switch]$AllowMissingCpuTemperature
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$binary = (Get-Item -LiteralPath $BWinfo).FullName
$directory = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDirectory)
$null = [IO.Directory]::CreateDirectory($directory)
$run = 'stability-' + [DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss') + '-' + [Guid]::NewGuid().ToString('N').Substring(0, 8)
$recording = Join-Path $directory "$run.ndjson"
$summary = Join-Path $directory "$run.json"

# A dedicated runspace keeps the monitor responsive. Two equal buffers share
# the requested memory budget. Each pass compares a fresh deterministic stream.
$work = {
    param($Cancel, [int]$HalfBytes, [int]$RunMs)
    $ErrorActionPreference = 'Stop'
    $a = [byte[]]::new($HalfBytes)
    $b = [byte[]]::new($HalfBytes)
    $first = [Random]::new(31037)
    $second = [Random]::new(31037)
    $passes = 0
    $Cancel.CancelAfter($RunMs)
    while (!$Cancel.IsCancellationRequested) {
        $sum = 0L
        for ($n = 1; $n -le 1024; $n++) { $sum += $n * $n }
        if ($sum -ne 358438400L) { throw 'Integer sum-of-squares mismatch.' }
        $first.NextBytes($a)
        if ($Cancel.IsCancellationRequested) { break }
        $second.NextBytes($b)
        if (![Linq.Enumerable]::SequenceEqual[byte]($a, $b)) {
            throw 'Memory pattern mismatch.'
        }
        $passes++
    }
    return $passes
}

function Read-Thermals {
    param($Sensors)
    $cpu = $false
    $peak = $null
    foreach ($sensor in $Sensors) {
        if ($sensor.kind -ne 'thermal' -and $sensor.kind -notlike '*-temp') { continue }
        if ($sensor.value -notmatch '^\s*(-?\d+(?:\.\d+)?)\s*°C\s*$') { continue }
        $celsius = [double]::Parse($Matches[1], [Globalization.CultureInfo]::InvariantCulture)
        if ($null -eq $peak -or $celsius -gt $peak) { $peak = $celsius }
        if ($sensor.kind -eq 'cpu-temp' -or
            ($sensor.kind -in 'thermal','hwmon-temp','hwinfo-temp' -and
             $sensor.label -match 'CPU|coretemp|k10temp|zenpower|x86_pkg_temp|Tctl|Tdie|Core [#0-9]')) {
            $cpu = $true
        }
    }
    [pscustomobject]@{ CpuVisible = $cpu; Peak = $peak }
}

$monitor = [Diagnostics.Process]::new()
$monitor.StartInfo.FileName = $binary
$monitor.StartInfo.WorkingDirectory = $directory
$monitor.StartInfo.UseShellExecute = $false
$monitor.StartInfo.RedirectStandardOutput = $true
$monitor.StartInfo.StandardOutputEncoding = [Text.Encoding]::UTF8
$monitor.StartInfo.Arguments = "--cli --ndjson --watch 500 --count $(2 * $Seconds + 12)"
$worker = [PowerShell]::Create()
$cancel = [Threading.CancellationTokenSource]::new()
$null = $worker.AddScript($work.ToString()).AddArgument($cancel).AddArgument($MemoryMiB * 512KB).AddArgument(1000 * $Seconds)
$started = $false
$writer = $null
$pending = $null
$duration = [Diagnostics.Stopwatch]::new()
$state = [ordered]@{
    outcome = 'interrupted'
    secondsRequested = $Seconds
    elapsedSeconds = 0
    memoryMiB = $MemoryMiB
    stopC = $StopC
    missingCpuTemperature = $false
    allowMissingCpuTemperature = [bool]$AllowMissingCpuTemperature
    peakObservedC = $null
    samples = 0
    completedPasses = 0
    recording = [IO.Path]::GetFileName($recording)
}
try {
    $writer = [IO.StreamWriter]::new($recording, $false, [Text.UTF8Encoding]::new($false))
    $writer.AutoFlush = $true
    $started = $monitor.Start()
    if (!$started) { throw 'Could not start bwinfo.' }
    while ($true) {
        if ($duration.Elapsed.TotalSeconds -gt ($Seconds + 8)) { throw 'Worker timeout.' }
        $next = $monitor.StandardOutput.ReadLineAsync()
        $wait = [Diagnostics.Stopwatch]::StartNew()
        while (!$next.IsCompleted) {
            if ($null -ne $pending -and $pending.IsCompleted) { break }
            if ($wait.ElapsedMilliseconds -gt 3000) { throw 'Timed out waiting for telemetry.' }
            # Yield to a cancellable cmdlet while the child waits for its next sample.
            Start-Sleep -Milliseconds 50
        }
        if (!$next.IsCompleted) { break }
        $line = $next.GetAwaiter().GetResult()
        if (!$line) { throw 'The monitor stopped before the diagnostic ended.' }
        $sample = ConvertFrom-Json -InputObject $line
        if ($sample.report.memory.total_kb -le 0) { throw 'No memory telemetry.' }
        $thermal = Read-Thermals $sample.report.sensors
        $writer.WriteLine($line)
        $state.samples++
        if ($null -ne $thermal.Peak -and ($null -eq $state.peakObservedC -or $thermal.Peak -gt $state.peakObservedC)) {
            $state.peakObservedC = $thermal.Peak
        }
        if ($null -ne $thermal.Peak -and $thermal.Peak -ge $StopC) {
            $state.outcome = 'temperature-stop'
            throw "Reported temperature reached $($thermal.Peak) C. Limit is $StopC C."
        }
        if (!$thermal.CpuVisible -and !$state.missingCpuTemperature) {
            $state.missingCpuTemperature = $true
            if (!$AllowMissingCpuTemperature) {
                $state.outcome = 'missing-cpu-temperature'
                throw 'No identifiable CPU temperature. See docs/stability.md before allowing a run without CPU temperature visibility.'
            }
            Write-Warning 'No identifiable CPU temperature. The cutoff can act only on visible temperature sensors.'
        }
        if ($null -eq $pending) {
            $duration.Start()
            $pending = $worker.BeginInvoke()
        } elseif ($pending.IsCompleted) {
            break
        }
    }
    $duration.Stop()
    $state.completedPasses = [int]$worker.EndInvoke($pending)[0]
    if ($worker.HadErrors -or $state.completedPasses -lt 1 -or $state.samples -lt 2) {
        throw 'Insufficient completed passes or telemetry. Check the recording.'
    }
    $state.outcome = 'completed'
} catch {
    if ($state.outcome -eq 'interrupted') { $state.outcome = 'failed' }
    $state.error = $_.Exception.Message
    throw
} finally {
    $cancel.Cancel()
    $duration.Stop()
    $state.elapsedSeconds = $duration.Elapsed.TotalSeconds
    try {
        if ($started -and !$monitor.HasExited) {
            $monitor.Kill()
            $null = $monitor.WaitForExit(2000)
        }
    } finally {
        $monitor.Dispose()
        if ($null -ne $pending -and !$pending.IsCompleted) { $worker.Stop() }
        $worker.Dispose()
        $cancel.Dispose()
        if ($null -ne $writer) { $writer.Dispose() }
        [IO.File]::WriteAllText($summary, ($state | ConvertTo-Json), [Text.UTF8Encoding]::new($false))
    }
}
[pscustomobject]$state

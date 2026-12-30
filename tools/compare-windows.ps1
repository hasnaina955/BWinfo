#requires -Version 5.1
<#
.SYNOPSIS
Record one monitor's resource use or analyze the intervals in its CSV log.
.DESCRIPTION
Run once per application. The script never launches or reconfigures a target.
See docs/coverage.md for the matched-run protocol. Output is JSON on stdout.
#>
[CmdletBinding(DefaultParameterSetName = 'Process')]
param(
    [Parameter(Mandatory)]
    [ValidateSet('bwinfo', 'HWiNFO64')]
    [string]$Application,

    [Parameter(Mandatory)]
    [ValidateRange(1, 86400000)]
    [int]$ConfiguredMs,

    [Parameter(ParameterSetName = 'Process')]
    [ValidateRange(1, 2147483647)]
    [int]$ProcessId,

    [Parameter(ParameterSetName = 'Process')]
    [ValidateRange(1, 3600)]
    [int]$Seconds = 60,

    [Parameter(ParameterSetName = 'Process')]
    [ValidateRange(0, 600)]
    [int]$WarmupSeconds = 15,

    [Parameter(Mandatory, ParameterSetName = 'Log')]
    [string]$SensorLog,

    [Parameter(ParameterSetName = 'Log')]
    [string]$DateFormat = 'd.M.yyyy'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Measure-Distribution {
    param([double[]]$Values)
    if (!$Values.Count) { throw 'No observations available.' }
    $sorted = @($Values | Sort-Object)
    $low = [int][Math]::Floor(($sorted.Count - 1) / 2)
    $high = [int][Math]::Floor($sorted.Count / 2)
    [ordered]@{
        median = ($sorted[$low] + $sorted[$high]) / 2
        p95 = $sorted[[int][Math]::Ceiling(0.95 * $sorted.Count) - 1]
        max = $sorted[-1]
    }
}

function Measure-LogCadence {
    Add-Type -AssemblyName Microsoft.VisualBasic
    $path = (Resolve-Path -LiteralPath $SensorLog).ProviderPath
    $reader = [Microsoft.VisualBasic.FileIO.TextFieldParser]::new($path)
    $intervals = [Collections.Generic.List[double]]::new()
    $culture = [Globalization.CultureInfo]::InvariantCulture
    $last = $null
    $lastSample = 0
    try {
        $header = $reader.ReadLine()
        if (!$header) { throw 'Missing CSV header.' }
        $delimiter = if ($header -match '^[^,;]*;') { ';' } else { ',' }
        $reader.SetDelimiters($delimiter)
        while (!$reader.EndOfData) {
            $fields = $reader.ReadFields()
            if ($fields.Count -lt 2) { throw 'Expected two timestamp or index columns.' }
            if ($Application -eq 'bwinfo') {
                $stamp = [DateTimeOffset]::Parse($fields[0], $culture).UtcDateTime
                $sample = [long]$fields[1]
                # All metrics in a bwinfo sample share one timestamp and index.
                if ($sample -eq $lastSample -and $stamp -eq $last) { continue }
                if ($sample -le $lastSample) { throw 'Sample sequence restarted or is out of order.' }
                $lastSample = $sample
            } else {
                # HWiNFO CSV starts with local date and 24-hour time. Some
                # versions repeat header labels at the bottom of the log.
                if ($fields[0] -eq 'Date' -and $fields[1] -eq 'Time') { continue }
                $time = $fields[1].Replace(',', '.')
                $stamp = [DateTime]::ParseExact("$($fields[0]) $time", "$DateFormat H:m:s.FFFFFFF", $culture)
            }
            if ($null -ne $last) {
                $elapsed = ($stamp - $last).TotalMilliseconds
                if ($elapsed -le 0) { throw 'CSV timestamps must increase. Check date format, clock changes and CSV precision.' }
                $intervals.Add($elapsed)
            }
            $last = $stamp
        }
    } finally {
        $reader.Close()
    }
    if ($intervals.Count -lt 1) { throw 'At least two complete samples are required.' }
    [ordered]@{
        source = 'csv-timestamps'
        samples = $intervals.Count + 1
        intervalMs = Measure-Distribution $intervals.ToArray()
        intervalsOver150Percent = @($intervals | Where-Object { $_ -gt 1.5 * $ConfiguredMs }).Count
        rawIntervalsMs = $intervals.ToArray()
    }
}

function Measure-MonitorProcess {
    $targets = if ($ProcessId) { @(Get-Process -Id $ProcessId) } else { @(Get-Process -Name $Application) }
    if (@($targets).Count -ne 1) { throw 'Select one running process with -ProcessId.' }
    $process = @($targets)[0]
    if ($process.ProcessName -ne $Application) { throw 'The process name does not match -Application.' }
    $peer = if ($Application -eq 'bwinfo') { 'HWiNFO64' } else { 'bwinfo' }
    if (Get-Process -Name $peer -ErrorAction SilentlyContinue) {
        Write-Warning 'Both monitors are running. For independent trials, run only the target monitor.'
    }
    if (Get-Process -Name BWinfoSensors -ErrorAction SilentlyContinue) {
        Write-Warning 'This benchmark measures only the main process. Use workload-windows.ps1 for combined sensor helper costs.'
    }
    $exe = Get-Item -LiteralPath $process.Path
    $samples = [Collections.Generic.List[object]]::new()
    Start-Sleep -Seconds $WarmupSeconds
    $process.Refresh()
    if ($process.HasExited) { throw 'Target exited during warm-up.' }
    $baseline = $process.TotalProcessorTime
    $watch = [Diagnostics.Stopwatch]::StartNew()
    for ($i = 1; $i -le $Seconds; $i++) {
        $wait = 1000 * $i - $watch.ElapsedMilliseconds
        if ($wait -gt 0) { Start-Sleep -Milliseconds $wait }
        $process.Refresh()
        if ($process.HasExited) { throw 'Target exited before the run ended.' }
        $elapsed = $watch.Elapsed.TotalSeconds
        $cpu = ($process.TotalProcessorTime - $baseline).TotalSeconds
        $samples.Add([pscustomobject]@{
            elapsedSeconds = $elapsed
            cpuSeconds = $cpu
            workingSetBytes = $process.WorkingSet64
            privateBytes = $process.PrivateMemorySize64
        })
        # Skip ticks missed under load instead of counting the same instant twice.
        if ($elapsed -ge $i + 1) { $i = [int][Math]::Floor($elapsed) }
    }
    [ordered]@{
        source = 'process-counters'
        os = [Environment]::OSVersion.VersionString
        logicalProcessors = [Environment]::ProcessorCount
        executableBytes = $exe.Length
        executableVersion = $exe.VersionInfo.FileVersion
        executableSha256 = (Get-FileHash -Algorithm SHA256 -LiteralPath $exe.FullName).Hash
        warmupSeconds = $WarmupSeconds
        elapsedSeconds = $elapsed
        samples = $samples.Count
        cpuSeconds = $cpu
        meanCpuOneCorePercent = 100 * $cpu / $elapsed
        workingSetBytes = Measure-Distribution $samples.WorkingSetBytes
        privateBytes = Measure-Distribution $samples.PrivateBytes
        rawSamples = $samples.ToArray()
    }
}

$result = if ($PSCmdlet.ParameterSetName -eq 'Log') { Measure-LogCadence } else { Measure-MonitorProcess }
$result.application = $Application
$result.configuredIntervalMs = $ConfiguredMs
$result.recordedUtc = [DateTime]::UtcNow.ToString('o')
$result | ConvertTo-Json -Depth 5

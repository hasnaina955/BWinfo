#requires -Version 7.0
<#
Runs a local functional check with ordinary user privileges. No devices are
modified. The only files written are temporary captures in a private subfolder.
#>
[CmdletBinding()]
param(
    [string] $Exe = (Join-Path $PSScriptRoot '..' 'bwinfo.exe'),
    [ValidateRange(0,300)] [int] $CadenceSamples = 0,
    [switch] $Panel
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$Exe = (Resolve-Path -LiteralPath $Exe).ProviderPath
$dir = Join-Path ([IO.Path]::GetTempPath()) ('bwinfo-test-' + [guid]::NewGuid().ToString('N'))
[void][IO.Directory]::CreateDirectory($dir)

function Invoke-BWinfoCheck([string[]] $Options, [int] $Expected = 0, [hashtable] $Overrides = @{}) {
    $run = [Diagnostics.Process]::new()
    $run.StartInfo.FileName = $Exe
    $run.StartInfo.UseShellExecute = $false
    $run.StartInfo.Environment['BWINFO_ENERGY_DIR'] = 'off'
    foreach ($key in $Overrides.Keys) { $run.StartInfo.Environment[$key] = $Overrides[$key] }
    $run.StartInfo.RedirectStandardOutput = $true
    $run.StartInfo.RedirectStandardError = $true
    $run.StartInfo.StandardOutputEncoding = [Text.Encoding]::UTF8
    $run.StartInfo.ArgumentList.Add('--cli')
    foreach ($arg in $Options) { $run.StartInfo.ArgumentList.Add($arg) }
    try {
        [void]$run.Start()
        $stdout = $run.StandardOutput.ReadToEndAsync()
        $stderr = $run.StandardError.ReadToEndAsync()
        if (!$run.WaitForExit(60000)) {
            $run.Kill()
            throw "Timed out running $Options"
        }
        if ($run.ExitCode -ne $Expected) { throw "Failed $Options with exit $($run.ExitCode) $($stderr.Result)" }
        return $stdout.Result
    } finally { $run.Dispose() }
}

try {
    $version = (Invoke-BWinfoCheck @('--version')).Trim()
    $fileVersion = (Get-Item -LiteralPath $Exe).VersionInfo.ProductVersion
    if ($version -ne "bwinfo $fileVersion") { throw "Unexpected version output: $version" }
    if ((Invoke-BWinfoCheck @('--help')) -notmatch 'USAGE:') { throw 'Help text missing.' }
    $null = Invoke-BWinfoCheck @('--bad-option') 2
    $json = Invoke-BWinfoCheck @('--json')
    $report = $json | ConvertFrom-Json
    foreach ($key in 'system','cpu','memory','network','disks','power','sensors','usb','pci') {
        if ($null -eq $report.PSObject.Properties[$key]) { throw "Missing section $key" }
    }
    if ($report.cpu.logical_threads -lt 1 -or $report.memory.total_kb -lt 1) { throw 'CPU or memory unavailable.' }
    $file = Join-Path $dir 'latest.json'
    $lines = (Invoke-BWinfoCheck @('--ndjson','--watch','125','--count','2','--publish',$file)).Trim() -split '\r?\n'
    if ($lines.Count -ne 2) { throw 'Expected two NDJSON reports.' }
    $last = $lines[1] | ConvertFrom-Json
    $snapshot = [IO.File]::ReadAllText($file) | ConvertFrom-Json
    if ($last.sample -ne 2 -or $snapshot.memory.used_kb -ne $last.report.memory.used_kb) { throw 'Snapshot mismatch.' }
    $null = Invoke-BWinfoCheck @('--diff',$file)
    $health = Invoke-BWinfoCheck @('--diagnose','--json') | ConvertFrom-Json
    if (!$health.diagnostics.coverage.Count -or $health.diagnostics.sensors -lt 1) {
        throw 'Diagnostic coverage missing.'
    }
    $diagnosticHtml = Invoke-BWinfoCheck @('--diagnose','--html')
    if (!$diagnosticHtml.Contains('Hardware diagnostics') -or !$diagnosticHtml.Contains('CPU temperature')) {
        throw 'Diagnostic HTML missing.'
    }
    $csv = @(Invoke-BWinfoCheck @('--csv','--mem') | ConvertFrom-Csv)
    if ($csv.Count -lt 1) { throw 'No memory CSV rows.' }
    $meter = Join-Path $dir 'watts.txt'
    foreach ($case in @('INR 8.50 1.70', 'EUR 0.30 0.06', 'USD 0.15 0.03', 'USD 0 0.00')) {
        $code, $rate, $hourly = $case.Split(' ')
        [IO.File]::WriteAllText($meter, '200')
        $prices = Invoke-BWinfoCheck @('--energy','--watch','250','--count','2') 0 @{
            BWINFO_WATTS_FILE = $meter
            BWINFO_CURRENCY = $code
            BWINFO_PRICE_PER_KWH = $rate
        }
        if (!$prices.Contains("$code/h $hourly ") -or !$prices.Contains("Session cost $code ")) {
            throw "Incorrect cost for $case at 200 W ($prices)"
        }
    }
    if ($CadenceSamples) {
        $count = $CadenceSamples + 1
        $stream = Invoke-BWinfoCheck @('--ndjson','--watch','100','--count',"$count")
        $frames = @($stream.Trim() -split '\r?\n')
        if ($frames.Count -ne $count) { throw 'Missing NDJSON frames.' }
        $intervals = [Collections.Generic.List[double]]::new()
        $gaps = 0
        $lastTime = $null
        $expected = [int]$report.cpu.logical_threads
        for ($i = 0; $i -lt $frames.Count; $i++) {
            $frame = $frames[$i] | ConvertFrom-Json
            $now = [DateTimeOffset]$frame.timestamp
            if ($frame.sample -ne $i + 1) { throw 'Out-of-order sample.' }
            if ($i) {
                $intervals.Add(($now - $lastTime).TotalMilliseconds)
                $cores = @($frame.report.sensors | Where-Object kind -eq 'cpu-core-load')
                if ($cores.Count -ne $expected -or @($cores.name | Sort-Object -Unique).Count -ne $expected) {
                    $gaps++
                }
            }
            $lastTime = $now
        }
        $times = @($intervals | Sort-Object)
        $p95 = $times[[math]::Ceiling($times.Count * 0.95) - 1]
        $late = @($times | Where-Object { $_ -gt 150 }).Count
        Write-Host "100 ms cadence across $CadenceSamples intervals. p95 $p95 ms. $late over 150 ms. $gaps incomplete core samples."
        if ($gaps) { throw 'Missing or duplicated logical CPU readings after warm-up.' }
    }
    [xml] $xml = Invoke-BWinfoCheck @('--xml')
    if (!$xml.DocumentElement) { throw 'XML document missing.' }
    if ((Invoke-BWinfoCheck @('--html')) -notmatch '<html') { throw 'HTML document missing.' }
    # Use a low threshold to exercise alert exit status and alert reporting.
    $alerts = (Invoke-BWinfoCheck @('--ndjson','--watch','125','--count','2','--alert-memory','1') 3).Trim() -split '\r?\n'
    if ($alerts.Count -ne 2 -or !(($alerts[0] | ConvertFrom-Json).alerts.Count)) { throw 'Missing memory alert.' }
    if ($Panel) {
        if (!$IsWindows) { throw 'The sensor panel requires Windows.' }
        $window = [Diagnostics.Process]::new()
        $window.StartInfo.FileName = $Exe
        $window.StartInfo.UseShellExecute = $false
        $window.StartInfo.ArgumentList.Add('--panel')
        $window.StartInfo.Environment['BWINFO_ENERGY_DIR'] = 'off'
        [void]$window.Start()
        try {
            $timer = [Diagnostics.Stopwatch]::StartNew()
            do {
                Start-Sleep -Milliseconds 250
                $window.Refresh()
                if ($window.HasExited) { throw "Panel exited during startup ($($window.ExitCode))." }
            } until ($window.MainWindowTitle -like '*Sensor panel*' -or $timer.Elapsed.TotalSeconds -gt 45)
            if ($window.MainWindowTitle -notlike '*Sensor panel*') { throw 'Sensor panel did not open.' }
            Start-Sleep -Seconds 2
            $window.Refresh()
            if (!$window.Responding -or !$window.CloseMainWindow()) { throw 'Panel stopped responding.' }
            if (!$window.WaitForExit(15000) -or $window.ExitCode -ne 0) { throw 'Panel failed to shut down cleanly.' }
            Write-Host 'Win32 sensor panel opened, responded and closed cleanly.'
        } finally {
            if (!$window.HasExited) { $window.Kill() }
            $window.Dispose()
        }
    }
    [pscustomobject]@{
        Outcome = 'PASS'
        Build = $version
        SHA256 = (Get-FileHash -Algorithm SHA256 -LiteralPath $Exe).Hash
        LogicalProcessors = $report.cpu.logical_threads
        Sensors = @($report.sensors).Count
        MemoryKiB = $report.memory.total_kb
    }
} finally {
    if ([IO.Directory]::Exists($dir)) { [IO.Directory]::Delete($dir, $true) }
}

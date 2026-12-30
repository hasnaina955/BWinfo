#requires -Version 7.4
<#
.SYNOPSIS
Measure a single Windows monitor or a no-monitor control. See docs/workload-windows.md.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [ValidateSet('Control','bwinfo','HWiNFO64')] [string] $Application,
    [ValidateSet('Idle','Compression','Render','Game')] [string] $Workload = 'Idle',
    [ValidateRange(1,86400)] [int] $Seconds = 600,
    [ValidateRange(0,600)] [int] $WarmupSeconds = 15,
    [ValidateRange(1,86400000)] [int] $ConfiguredMs = 1500,
    [ValidateRange(1,2147483647)] [int] $ProcessId,
    [ValidateRange(1,2147483647)] [int] $GameProcessId,
    [string] $Exe,
    [switch] $Panel,
    [string] $OutputDirectory = '.'
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
if (!$IsWindows) { throw 'Run this benchmark on Windows.' }
if ($Exe -and ($Application -ne 'bwinfo' -or $ProcessId)) { throw 'Use -Exe only to launch BWinfo without -ProcessId.' }
if ($Panel -and !$Exe) { throw '-Panel requires -Exe.' }
if ($Application -eq 'Control' -and $ProcessId) { throw 'Control requires both monitors closed.' }
if (($Workload -eq 'Game') -ne [bool]$GameProcessId) { throw 'Supply -GameProcessId only and always for Game.' }
$synthetic = $Workload -in 'Compression','Render'
if ($synthetic) {
    if (!$PSBoundParameters.ContainsKey('Seconds')) { $Seconds = 30 }
    if (!$PSBoundParameters.ContainsKey('WarmupSeconds')) { $WarmupSeconds = 3 }
    if ($Seconds + $WarmupSeconds -gt 60) { throw 'Limit synthetic work to 60 seconds including warm-up.' }
}

# Query only limited information. Process.Path and full process handles can be
# unavailable across integrity levels. Never guess a path from an installation.
Add-Type -CompilerOptions '/optimize' -TypeDefinition @'
using System;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using Microsoft.Win32.SafeHandles;

namespace BWinfoTrial {
    public static class Counters {
        [DllImport("kernel32.dll", SetLastError=true)]
        static extern SafeProcessHandle OpenProcess(int access, bool inherit, int id);
        [DllImport("kernel32.dll", SetLastError=true)]
        static extern bool GetProcessTimes(SafeProcessHandle h, out long created, out long exited,
                                           out long kernel, out long user);
        [DllImport("kernel32.dll", CharSet=CharSet.Unicode)]
        static extern bool QueryFullProcessImageName(SafeProcessHandle h, int flags, StringBuilder path, ref int size);

        public static (long Created, double CpuSeconds, string Path) Read(int id, bool identify) {
            using var h = OpenProcess(0x1000, false, id); // PROCESS_QUERY_LIMITED_INFORMATION
            if (h.IsInvalid || !GetProcessTimes(h, out long created, out _, out long kernel, out long user))
                throw new Win32Exception(Marshal.GetLastWin32Error());
            string path = null;
            if (identify) {
                var buf = new StringBuilder(32768);
                int size = buf.Capacity;
                if (QueryFullProcessImageName(h, 0, buf, ref size)) path = buf.ToString();
            }
            return (created, (kernel + user) / 1e7, path);
        }
    }

    // One background thread, no child processes. A deadline independent of the
    // sampler bounds work even if a process query blocks.
    public sealed class Worker : IDisposable {
        readonly Thread thread;
        readonly ManualResetEvent stop = new ManualResetEvent(false);
        readonly byte[] block = new byte[1024 * 1024];
        readonly int[] pixels = new int[640 * 360];
        readonly bool render;
        readonly int seconds;
        int completed;
        public int Completed => Volatile.Read(ref completed);
        public Exception Failure { get; private set; }
        public readonly Stopwatch Clock = new Stopwatch();
        public readonly System.Collections.Generic.List<double> DurationsMs = new();

        public Worker(bool render, int seconds) {
            this.render = render;
            this.seconds = seconds;
            new Random(31037).NextBytes(block);
            for (int i = 0; i < block.Length; i++) block[i] &= 31;
            thread = new Thread(Run) { IsBackground = true };
        }
        public void Start() { Clock.Start(); thread.Start(); }
        public void Dispose() {
            stop.Set();
            if (thread.IsAlive) thread.Join();
            stop.Dispose();
        }

        void Run() {
            try {
                int next = 0;
                while (!stop.WaitOne(0)) {
                    double start = Clock.Elapsed.TotalSeconds;
                    if (start >= seconds) break;
                    if (render) {
                        // Skip expired 60 Hz slots instead of drawing a burst.
                        int slot = (int)(start * 60);
                        if (slot < next) {
                            stop.WaitOne((int)Math.Ceiling((next / 60.0 - start) * 1000));
                            continue;
                        }
                        Draw(slot);
                        next = slot + 1;
                    } else {
                        using var stream = new DeflateStream(Stream.Null, CompressionLevel.Optimal, true);
                        stream.Write(block, 0, block.Length);
                    }
                    double end = Clock.Elapsed.TotalSeconds;
                    if (end > seconds) break;
                    DurationsMs.Add((end - start) * 1000);
                    Interlocked.Increment(ref completed);
                }
            } catch (Exception e) { Failure = e; }
        }

        // Offscreen CPU rasterizer. Shade a sphere under a rotating light.
        void Draw(int slot) {
            double lx = Math.Cos(slot * .02), lz = Math.Sin(slot * .02);
            for (int y = 0, i = 0; y < 360; y++) {
                double ny = (y - 180) / 168.0;
                for (int x = 0; x < 640; x++, i++) {
                    double nx = (x - 320) / 168.0, zz = 1 - nx*nx - ny*ny;
                    pixels[i] = zz < 0 ? 0 : 0x010101 * (int)(255 * Math.Max(0, nx*lx + Math.Sqrt(zz)*lz));
                }
            }
        }
    }
}
'@

function Get-Summary([double[]] $Values) {
    if (!$Values.Count) { return $null }
    [array]::Sort($Values)
    $n = $Values.Count
    $stats = $Values | Measure-Object -Average -StandardDeviation
    [ordered]@{
        mean = $stats.Average
        sampleStdDev = if ($n -gt 1) { $stats.StandardDeviation }
        median = ($Values[[math]::Floor(($n-1)/2)] + $Values[[math]::Floor($n/2)]) / 2
        p95 = $Values[[math]::Ceiling(0.95*$n)-1]
        max = $Values[-1]
    }
}

function Get-MemorySummary([long[]] $Values) {
    $result = Get-Summary $Values
    $result.first = $Values[0]
    $result.last = $Values[-1]
    $result.deltaBytes = $Values[-1] - $Values[0]
    return $result
}

function Get-ProcessSummary($Rows) {
    $cpu = $Rows[-1].cpuSeconds - $Rows[0].cpuSeconds
    $elapsed = $Rows[-1].elapsedSeconds - $Rows[0].elapsedSeconds
    $rates = for ($i = 1; $i -lt $Rows.Count; $i++) {
        100 * ($Rows[$i].cpuSeconds - $Rows[$i-1].cpuSeconds) / ($Rows[$i].elapsedSeconds - $Rows[$i-1].elapsedSeconds)
    }
    [ordered]@{
        cpuSeconds = $cpu
        meanCpuOneCorePercent = 100 * $cpu / $elapsed
        intervalCpuOneCorePercent = Get-Summary $rates
        workingSetBytes = Get-MemorySummary $Rows.workingSetBytes
        privateBytes = Get-MemorySummary $Rows.privateBytes
    }
}

function Get-Monitors {
    Get-Process -Name bwinfo,HWiNFO64 -ErrorAction SilentlyContinue
}

function Assert-Isolation {
    $running = @(Get-Monitors)
    $helpers = @(Get-Process -Name BWinfoSensors -ErrorAction SilentlyContinue)
    if ($helper) {
        if ($helpers.Count -ne 1 -or $helpers[0].Id -ne $helper.Id) { throw 'Sensor helper changed during trial.' }
    } elseif ($helpers.Count) { throw 'Unexpected sensor helper. Close it before independent control or HWiNFO trials.' }
    if ($monitor) {
        if ($running.Count -ne 1 -or $running[0].Id -ne $monitor.Id) { throw 'Monitor exited or a second monitor started.' }
    } elseif ($running.Count) { throw 'Control or launch requires both monitors closed, including tray icons.' }
}

function Read-Counters($Target, $Created) {
    $Target.Refresh()
    $resident = $Target.WorkingSet64
    $commit = $Target.PrivateMemorySize64
    $times = [BWinfoTrial.Counters]::Read($Target.Id, $false)
    if ($times.Item1 -ne $Created) { throw 'Process identity changed.' }
    [ordered]@{
        elapsedSeconds = $clock.Elapsed.TotalSeconds
        cpuSeconds = $times.Item2
        workingSetBytes = $resident
        privateBytes = $commit
    }
}

function Read-Sample {
    Assert-Isolation
    $appRow = if ($monitor) { Read-Counters $monitor $monitorIdentity.Item1 }
    $helperRow = if ($helper) { Read-Counters $helper $helperIdentity.Item1 }
    $samples.Add([pscustomobject]@{
        elapsedSeconds = $clock.Elapsed.TotalSeconds
        completedUnits = if ($worker) { $worker.Completed }
        monitor = $appRow
        helper = $helperRow
        combined = if ($helperRow) {
            [ordered]@{
                elapsedSeconds = $appRow.elapsedSeconds
                cpuSeconds = $appRow.cpuSeconds + $helperRow.cpuSeconds
                workingSetBytes = $appRow.workingSetBytes + $helperRow.workingSetBytes
                privateBytes = $appRow.privateBytes + $helperRow.privateBytes
            }
        }
        game = if ($game) { Read-Counters $game $gameIdentity.Item1 }
    })
}

$directory = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDirectory)
$null = [IO.Directory]::CreateDirectory($directory)
$stamp = [DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss-fffffff')
$out = Join-Path $directory "workload-$Application-$Workload-$stamp.json"
$samples = [Collections.Generic.List[object]]::new()
$report = [ordered]@{
    source = 'windows-workload-v1'
    status = 'cancelled'
    stage = 'setup'
    application = $Application
    workload = $Workload
    configuredIntervalMs = if ($Application -ne 'Control' -and ($Exe -or $PSBoundParameters.ContainsKey('ConfiguredMs'))) { $ConfiguredMs }
    requestedSeconds = $Seconds
    warmupSeconds = $WarmupSeconds
    logicalProcessors = [Environment]::ProcessorCount
    os = [Environment]::OSVersion.VersionString
    runtime = [Environment]::Version.ToString()
    view = $null
    executableSha256 = $null
    monitor = $null
    helper = $null
    combined = $null
    game = $null
    work = $null
    rawSamples = $samples
}
$monitor = $game = $ready = $worker = $helper = $null
$owned = $false
try {
    if ($Application -eq 'bwinfo') {
        $helpers = @(Get-Process -Name BWinfoSensors -ErrorAction SilentlyContinue)
        if ($helpers.Count -gt 1) { throw 'Expected at most one BWinfoSensors helper.' }
        if ($helpers.Count) {
            $helper = $helpers[0]
            $helperIdentity = [BWinfoTrial.Counters]::Read($helper.Id, $false)
        }
    }
    if ($GameProcessId) {
        $game = Get-Process -Id $GameProcessId
        if ($game.Id -eq $PID -or $game.ProcessName -in 'bwinfo','HWiNFO64') { throw 'Select a separate game process.' }
        $gameIdentity = [BWinfoTrial.Counters]::Read($game.Id, $false)
    }
    if ($Exe) {
        Assert-Isolation
        $file = Get-Item -LiteralPath $Exe
        if ($file.Name -ne 'bwinfo.exe' -or $file.PSIsContainer) { throw 'Select a trusted bwinfo.exe.' }
        $name = 'Local\BWinfoReady-' + [guid]::NewGuid().ToString('N')
        $ready = [Threading.EventWaitHandle]::new($false, 'ManualReset', $name)
        $monitor = [Diagnostics.Process]::new()
        $monitor.StartInfo.UseShellExecute = $false
        $monitor.StartInfo.FileName = $file.FullName
        if ($Panel) { $monitor.StartInfo.Arguments = '--panel' }
        $monitor.StartInfo.EnvironmentVariables['BWINFO_READY_EVENT'] = $name
        $owned = $monitor.Start()
        if (!$owned) { throw 'Could not launch BWinfo.' }
        $timer = [Diagnostics.Stopwatch]::StartNew()
        while (!$ready.WaitOne(100)) {
            if ($monitor.HasExited -or $timer.Elapsed.TotalSeconds -gt 60) { throw 'BWinfo did not signal populated data.' }
        }
    } elseif ($Application -ne 'Control') {
        $running = @(Get-Monitors)
        if ($running.Count -ne 1 -or $running[0].ProcessName -ne $Application -or
            ($ProcessId -and $running[0].Id -ne $ProcessId)) { throw 'Start only the requested monitor and check -ProcessId.' }
        $monitor = $running[0]
    }
    Assert-Isolation
    if ($monitor) {
        $monitorIdentity = [BWinfoTrial.Counters]::Read($monitor.Id, $true)
        $path = $monitorIdentity.Item3
        if ($path -and [IO.Path]::GetFileName($path) -eq "$Application.exe") {
            try { $report.executableSha256 = (Get-FileHash -Algorithm SHA256 -LiteralPath $path).Hash }
            catch { Write-Warning 'Could not hash the running monitor image.' }
        }
        if ($Application -eq 'bwinfo') {
            $monitor.Refresh()
            $report.view = if ($monitor.MainWindowTitle -like '*Sensor panel*') { 'Panel' }
                elseif ($monitor.MainWindowHandle -ne [IntPtr]::Zero) { 'Dashboard' } else { 'Unknown' }
            if ($owned -and ($report.view -eq 'Unknown' -or ($report.view -eq 'Panel') -ne [bool]$Panel)) {
                throw 'BWinfo did not open the requested view. Use -Panel if the dashboard is unavailable.'
            }
        }
    }
    $report.stage = 'warmup'
    if ($synthetic -and $WarmupSeconds) {
        $worker = [BWinfoTrial.Worker]::new(($Workload -eq 'Render'), $WarmupSeconds)
        $worker.Start()
    }
    if ($WarmupSeconds) { Start-Sleep -Seconds $WarmupSeconds }
    if ($worker) {
        $worker.Dispose()
        $failure = $worker.Failure
        $worker = $null
        if ($failure) { throw $failure }
    }

    $report.stage = 'measurement'
    $clock = [Diagnostics.Stopwatch]::new()
    if ($synthetic) {
        $worker = [BWinfoTrial.Worker]::new(($Workload -eq 'Render'), $Seconds)
        $clock = $worker.Clock
    }
    Read-Sample
    if ($worker) { $worker.Start() } else { $clock.Start() }
    for ($i = 1; $i -le $Seconds; $i++) {
        $delay = 1000 * $i - $clock.ElapsedMilliseconds
        if ($delay -gt 0) { Start-Sleep -Milliseconds $delay }
        Read-Sample
        $i = [math]::Max($i, [int][math]::Floor($clock.Elapsed.TotalSeconds))
    }
    if ($worker) {
        $worker.Dispose()
        $finished = $worker
        $worker = $null
        if ($finished.Failure) { throw $finished.Failure }
        $report.work = [ordered]@{
            unit = if ($Workload -eq 'Render') { 'softwareFrame' } else { 'MiB' }
            completed = $finished.Completed
            unitsPerSecond = $finished.Completed / $Seconds
            missedFrameSlots = if ($Workload -eq 'Render') { $Seconds * 60 - $finished.Completed }
            unitDurationMs = Get-Summary $finished.DurationsMs.ToArray()
        }
    }
    $report.elapsedSeconds = $samples[-1].elapsedSeconds
    $report.missedSampleTicks = $Seconds + 1 - $samples.Count
    if ($monitor) { $report.monitor = Get-ProcessSummary $samples.monitor }
    if ($helper) {
        $report.helper = Get-ProcessSummary $samples.helper
        $report.combined = Get-ProcessSummary $samples.combined
    }
    if ($game) { $report.game = Get-ProcessSummary $samples.game }
    $report.status = if ($report.missedSampleTicks -or ($synthetic -and !$report.work.completed) -or
        ($game -and !$report.game.cpuSeconds)) { 'partial' } else { 'complete' }
    $report.stage = 'finished'
} catch {
    $report.status = 'failed'
    throw
} finally {
    if ($worker) { $worker.Dispose() }
    if ($ready) { $ready.Dispose() }
    if ($helper) { $helper.Dispose() }
    if ($game) { $game.Dispose() }
    if ($monitor) {
        try {
            if ($owned -and !$monitor.HasExited) {
                $null = $monitor.CloseMainWindow()
                if (!$monitor.WaitForExit(10000)) { throw 'Close the launched BWinfo window manually.' }
            }
        } catch {
            $report.status = 'failed'
            $report.stage = 'cleanup'
            Write-Warning $_.Exception.Message
        } finally { $monitor.Dispose() }
    }
    $report | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $out -Encoding utf8
}
if ($report.status -eq 'failed') { throw 'Trial cleanup failed. Review the JSON and close the owned window.' }
$out

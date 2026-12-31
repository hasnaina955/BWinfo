# Compile the provider once at build time. Only the allowlisted runtime files
# in sensor-files.inc are included in the portable application.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Destination,
    [string]$Archive,
    [switch]$Bundle
)
$ErrorActionPreference = 'Stop'
$hash = '086D9F1B5A99E643EDC2CFAAAC16051685B551E4C5AC0B32A57C58C0E529C001'
$url = 'https://github.com/LibreHardwareMonitor/LibreHardwareMonitor/releases/download/v0.9.6/LibreHardwareMonitor.zip'
$csc = Join-Path $env:SystemRoot 'Microsoft.NET\Framework64\v4.0.30319\csc.exe'
if (!(Test-Path -LiteralPath $csc)) { throw 'Requires the x64 .NET Framework C# compiler.' }
$Destination = (New-Item -ItemType Directory -Path $Destination -ErrorAction Stop).FullName
if (!$Archive) {
    $Archive = Join-Path $Destination 'LibreHardwareMonitor.zip'
    Invoke-WebRequest -Uri $url -OutFile $Archive
}
if ((Get-FileHash -LiteralPath $Archive -Algorithm SHA256).Hash -ne $hash) {
    throw 'Unexpected LibreHardwareMonitor 0.9.6 archive digest.'
}
Add-Type -AssemblyName System.IO.Compression.FileSystem
$files = [ordered]@{}
foreach ($line in Get-Content -LiteralPath "$PSScriptRoot\sensor-files.inc") {
    if ($line -cnotmatch '^SENSOR_FILE\((\d+), "([a-zA-Z0-9._-]+\.(?:dll|exe))"\)$') {
        throw "Invalid resource entry $line"
    }
    $files.Add($Matches[2], $Matches[1])
}
$zip = [IO.Compression.ZipFile]::OpenRead((Resolve-Path -LiteralPath $Archive).Path)
try {
    foreach ($name in $files.Keys) {
        if ($name -eq 'BWinfoSensors.exe') { continue }
        $entry = $zip.GetEntry($name)
        if (!$entry) { throw "Missing provider dependency $name" }
        [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, (Join-Path $Destination $name))
    }
} finally { $zip.Dispose() }
$target = if ($Bundle) { '/target:winexe' } else { '/target:exe' }
& $csc /nologo /optimize+ /platform:x64 $target "/r:$Destination\LibreHardwareMonitorLib.dll" "/r:$Destination\DiskInfoToolkit.dll" "/out:$Destination\BWinfoSensors.exe" "$PSScriptRoot\BWinfoSensors.cs"
if ($LASTEXITCODE -ne 0) { throw "Sensor helper compilation failed ($LASTEXITCODE)" }
if ($Bundle) {
    Copy-Item -LiteralPath "$PSScriptRoot\..\docs\sensor-notices.txt" -Destination $Destination
    $rc = foreach ($name in $files.Keys) { '{0} RCDATA "{1}"' -f $files[$name], $name }
    $rc += '420 RCDATA "sensor-notices.txt"'
    Set-Content -LiteralPath "$Destination\sensors.rc" -Encoding ascii -Value $rc
}
Get-FileHash -LiteralPath "$Destination\BWinfoSensors.exe"

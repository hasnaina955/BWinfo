# Build the optional Windows x64 companion from the upstream .NET Framework binaries.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Destination,
    [string]$Archive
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
$zip = [IO.Compression.ZipFile]::OpenRead((Resolve-Path -LiteralPath $Archive).Path)
try {
    foreach ($entry in $zip.Entries) {
        if ($entry.FullName -ne $entry.Name -or $entry.Name -notmatch '^[a-zA-Z0-9._-]+\.dll$') { continue }
        [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, (Join-Path $Destination $entry.Name))
    }
} finally { $zip.Dispose() }
& $csc /nologo /optimize+ /platform:x64 "/r:$Destination\LibreHardwareMonitorLib.dll" "/out:$Destination\BWinfoSensors.exe" "$PSScriptRoot\BWinfoSensors.cs"
if ($LASTEXITCODE -ne 0) { throw "Sensor helper compilation failed ($LASTEXITCODE)" }
Get-FileHash -LiteralPath "$Destination\BWinfoSensors.exe"

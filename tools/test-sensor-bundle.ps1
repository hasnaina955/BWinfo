#requires -Version 7.2
# Read only. No elevation, driver, hardware polling or child helper required.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Exe,
    [Parameter(Mandatory)][string]$BundleDirectory
)
$ErrorActionPreference = 'Stop'
$Exe = (Resolve-Path -LiteralPath $Exe).ProviderPath
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class BWBundleCheck {
    [DllImport("kernel32", CharSet = CharSet.Unicode, SetLastError=true)]
    public static extern IntPtr LoadLibraryEx(string path, IntPtr file, uint flags);
    [DllImport("kernel32")] public static extern bool FreeLibrary(IntPtr module);
    [DllImport("kernel32", EntryPoint="FindResourceW")]
    static extern IntPtr FindResource(IntPtr module, IntPtr id, IntPtr type);
    [DllImport("kernel32")] static extern uint SizeofResource(IntPtr module, IntPtr resource);
    [DllImport("kernel32")] static extern IntPtr LoadResource(IntPtr module, IntPtr resource);
    [DllImport("kernel32")] static extern IntPtr LockResource(IntPtr memory);
    public static byte[] Resource(IntPtr module, int id) {
        var resource = FindResource(module, (IntPtr)id, (IntPtr)10);
        var size = SizeofResource(module, resource);
        if (size == 0) throw new Exception("Missing RCDATA " + id);
        var bytes = new byte[size];
        Marshal.Copy(LockResource(LoadResource(module, resource)), bytes, 0, bytes.Length);
        return bytes;
    }
}
'@
$stream = [IO.File]::OpenRead($Exe)
$reader = [System.Reflection.PortableExecutable.PEReader]::new($stream)
try {
    $config = $reader.PEHeaders.PEHeader.LoadConfigTableDirectory
    if ($config.Size -lt 80) { throw 'Missing PE32+ loader configuration' }
    $section = $reader.GetSectionData($config.RelativeVirtualAddress).GetReader()
    $section.Offset = 78 # IMAGE_LOAD_CONFIG_DIRECTORY64.DependentLoadFlags
    if ($section.ReadUInt16() -ne 0x800) { throw 'Expected System32-only implicit imports' }
} finally { $reader.Dispose(); $stream.Dispose() }

$module = [BWBundleCheck]::LoadLibraryEx($Exe, [IntPtr]::Zero, 0x22) # map as data only
if (!$module) { throw 'Could not map the portable executable' }
try {
    $entries = Get-Content -LiteralPath (Join-Path $BundleDirectory 'sensors.rc')
    if ($entries.Count -ne 11) { throw 'Unexpected sensor bundle manifest' }
    foreach ($entry in $entries) {
        if ($entry -notmatch '^(\d+) RCDATA "([a-zA-Z0-9._-]+)"$') { throw 'Invalid resource entry' }
        $name = $Matches[2]
        $data = [BWBundleCheck]::Resource($module, [int]$Matches[1])
        $hash = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($data))
        $source = Join-Path $BundleDirectory $name
        if ($hash -ne (Get-FileHash -LiteralPath $source).Hash) { throw "Resource mismatch for $name" }
        if ($name -eq 'BWinfoSensors.exe') {
            $pe = [BitConverter]::ToInt32($data, 0x3c)
            if ([BitConverter]::ToUInt16($data, $pe+4) -ne 0x8664 -or
                [BitConverter]::ToUInt16($data, $pe+24+68) -ne 2) {
                throw 'The bundled sensor helper must be a console-free x64 Windows application.'
            }
        }
    }
} finally { [void][BWBundleCheck]::FreeLibrary($module) }
$notices = & $Exe --sensor-notices | Out-String
if ($LASTEXITCODE -or $notices -notmatch 'LibreHardwareMonitorLib 0.9.6') { throw 'Missing sensor notices' }
& $Exe --bwinfo-provider 0 | Out-Null
if ($LASTEXITCODE -ne 1) { throw 'Invalid helper owner was accepted' }
Write-Host 'Verified all sensor resources, console-free helper, loader flags, notices and invalid owner rejection.'

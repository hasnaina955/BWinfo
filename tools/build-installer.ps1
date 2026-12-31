# Build a self-contained offline installer and a small, separate update manager.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Exe,
    [Parameter(Mandatory)][ValidatePattern('^\d+\.\d+\.\d+$')][string]$Version,
    [Parameter(Mandatory)][string]$Destination
)
$ErrorActionPreference = 'Stop'
$csc = Join-Path $env:SystemRoot 'Microsoft.NET\Framework64\v4.0.30319\csc.exe'
if (!(Test-Path -LiteralPath $csc)) { throw 'Requires the x64 .NET Framework C# compiler.' }
$app = Get-Item -LiteralPath $Exe
if ($app.VersionInfo.ProductName -cne 'BWinfo' -or $app.VersionInfo.FileVersion -cne "$Version.0" -or
    $app.VersionInfo.ProductVersion -cne $Version -or $app.Length -gt 128MB -or ([version]$Version).ToString() -cne $Version) {
    throw 'Expected bwinfo.exe with matching Windows version information.'
}
$destinationPath = [IO.Directory]::CreateDirectory($ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Destination)).FullName
$setup = Join-Path $destinationPath 'BWinfo-Setup.exe'
$source = Join-Path $PSScriptRoot 'installer'
$tempRoot = [IO.Path]::GetTempPath()
$work = (New-Item -ItemType Directory -Path (Join-Path $tempRoot ('BWinfo-setup-' + [guid]::NewGuid().ToString('N')))).FullName
try {
    $manager = Join-Path $work 'BWinfoUpdate.exe'
    $build = Join-Path $work 'Build.cs'
    $flags = @('/nologo', '/optimize+', '/platform:x64', '/target:winexe', '/r:System.Runtime.Serialization.dll',
        '/r:System.Windows.Forms.dll', '/r:System.Drawing.dll', '/r:Microsoft.CSharp.dll',
        "/win32icon:$PSScriptRoot\..\assets\bwinfo.ico")
    $inputs = @("$source\Release.cs", "$source\Installation.cs", "$source\Windows.cs", "$source\Program.cs", $build)
    $header = @"
using System.Reflection;
[assembly: AssemblyProduct("BWinfo")]
[assembly: AssemblyVersion("$Version.0")]
[assembly: AssemblyFileVersion("$Version.0")]
[assembly: AssemblyInformationalVersion("$Version")]
namespace BWinfoSetup {
    internal static class Build {
        internal const string Number = "$Version";
"@
    Set-Content -LiteralPath $build -Encoding ascii -Value ($header + ' } }')
    & $csc @flags "/out:$manager" @inputs
    if ($LASTEXITCODE) { throw "Update manager compilation failed ($LASTEXITCODE)." }
    $appHash = (Get-FileHash -LiteralPath $app.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
    $managerHash = (Get-FileHash -LiteralPath $manager -Algorithm SHA256).Hash.ToLowerInvariant()
    Set-Content -LiteralPath $build -Encoding ascii -Value @"
$header
        internal const string AppHash = "$appHash";
        internal const string ManagerHash = "$managerHash";
    }
}
"@
    & $csc @flags /define:SETUP "/resource:$($app.FullName),bwinfo.exe" "/resource:$manager,BWinfoUpdate.exe" "/out:$setup" @inputs
    if ($LASTEXITCODE) { throw "Setup compilation failed ($LASTEXITCODE)." }
    Get-FileHash -LiteralPath $setup -Algorithm SHA256
} finally {
    if ([IO.Path]::GetDirectoryName($work) -ne [IO.Path]::GetFullPath($tempRoot).TrimEnd('\') -or
        [IO.Path]::GetFileName($work) -cnotmatch '^BWinfo-setup-[0-9a-f]{32}$') { throw 'Unexpected temporary directory.' }
    Remove-Item -LiteralPath $work -Recurse -Force
}

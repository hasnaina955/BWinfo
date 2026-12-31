# Offline checks. The compiled harness omits Windows integration and never launches setup or bwinfo.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Exe,
    [Parameter(Mandatory)][string]$Setup
)
$ErrorActionPreference = 'Stop'
$csc = Join-Path $env:SystemRoot 'Microsoft.NET\Framework64\v4.0.30319\csc.exe'
$appPath = (Resolve-Path -LiteralPath $Exe).Path
$setupPath = (Resolve-Path -LiteralPath $Setup).Path
$source = Join-Path $PSScriptRoot 'installer'
$tempRoot = [IO.Path]::GetTempPath()
$work = (New-Item -ItemType Directory -Path (Join-Path $tempRoot ('BWinfo-test-' + [guid]::NewGuid().ToString('N')))).FullName
try {
    $fixture = Join-Path $work 'Previous.cs'
    Set-Content -LiteralPath $fixture -Encoding ascii -Value @'
using System.Reflection;
[assembly: AssemblyProduct("BWinfo")]
[assembly: AssemblyVersion("0.0.0.0")]
[assembly: AssemblyFileVersion("0.0.0.0")]
[assembly: AssemblyInformationalVersion("0.0.0")]
internal class Previous { public static void Main() { throw new System.Exception("Never run this fixture."); } }
'@
    & $csc /nologo /platform:x64 /target:winexe "/out:$work\bwinfo.exe" $fixture
    if ($LASTEXITCODE) { throw 'Fixture compilation failed.' }
    $harness = Join-Path $work 'InstallerTests.exe'
    & $csc /nologo /platform:x64 /target:exe /r:System.Runtime.Serialization.dll "/out:$harness" "$source\Release.cs" "$source\Installation.cs" "$source\InstallerTests.cs"
    if ($LASTEXITCODE) { throw 'Installer test compilation failed.' }
    & $harness $appPath $setupPath $work
    if ($LASTEXITCODE) { throw 'Installer checks failed.' }
} finally {
    if ([IO.Path]::GetDirectoryName($work) -ne [IO.Path]::GetFullPath($tempRoot).TrimEnd('\') -or
        [IO.Path]::GetFileName($work) -cnotmatch '^BWinfo-test-[0-9a-f]{32}$') { throw 'Unexpected temporary directory.' }
    Remove-Item -LiteralPath $work -Recurse -Force
}

# Builds "Alien Company.exe" with the C# compiler that is part of Windows (no download). -Test also builds and runs the tests on made-up folders.
param([string]$Out = '', [switch]$Test, [string]$Pictures = '')
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
if (-not $Out) { $Out = Join-Path (Split-Path -Parent (Split-Path -Parent $here)) 'build' }
New-Item -ItemType Directory -Force $Out | Out-Null
$net = Join-Path $env:SystemRoot 'Microsoft.NET\Framework\v4.0.30319'
$refs = 'WPF\PresentationFramework.dll', 'WPF\PresentationCore.dll', 'WPF\WindowsBase.dll', 'System.Xaml.dll', 'System.Core.dll', 'System.dll', 'System.Windows.Forms.dll',
    'System.IO.Compression.dll', 'System.IO.Compression.FileSystem.dll' | ForEach-Object { '/r:' + (Join-Path $net $_) }
$common = @('/nologo', '/warn:4', '/optimize+', '/platform:anycpu', "/res:$here\Window.xaml,Window.xaml", "/res:$here\options.txt,options.txt") + $refs
$sources = 'Core.cs', 'Saves.cs', 'Report.cs', 'Window.cs' | ForEach-Object { Join-Path $here $_ }
& "$net\csc.exe" @common /target:winexe "/win32manifest:$here\app.manifest" "/out:$Out\Alien Company.exe" $sources "$here\Main.cs"
if ($LASTEXITCODE) { throw 'the launcher does not build' }
Write-Host "built: $Out\Alien Company.exe"
if ($Test) {
    & "$net\csc.exe" @common /target:exe "/out:$Out\test_launcher.exe" $sources "$here\Tests.cs"
    if ($LASTEXITCODE) { throw 'the tests do not build' }
    & "$Out\test_launcher.exe" (Join-Path $Out 'launcher-test') $Pictures
    if ($LASTEXITCODE) { throw 'launcher tests failed' }
}
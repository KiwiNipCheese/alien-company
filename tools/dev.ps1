param(
    [ValidateSet('test','build')][string]$Command = 'build',
    [ValidateSet('all','net','game','runtime')][string]$Label = 'all',
    [ValidateRange(1,32)][int]$Jobs = 4,
    # Separate build trees let parallel workers build without corrupting
    # each other's Ninja state. Relative to the repository root.
    [string]$BuildDir = 'build'
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$root = Split-Path -Parent $PSScriptRoot
$watch = [Diagnostics.Stopwatch]::StartNew()

function Find-VisualStudio {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
    if (Test-Path -LiteralPath $vswhere) {
        $found = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if ($LASTEXITCODE -eq 0 -and $found) { return [string](@($found)[0]) }
    }
    $fallback = 'C:\Program Files\Microsoft Visual Studio\18\Community'
    if (Test-Path -LiteralPath "$fallback/VC/Auxiliary/Build/vcvars32.bat") { return $fallback }
    throw 'MSVC x86 tools were not found. Install the Visual Studio C++ desktop workload.'
}
function Toolchain {
    $vs = Find-VisualStudio
    $vcvars = Join-Path $vs 'VC/Auxiliary/Build/vcvars32.bat'
    # Capture the compiler environment once. Do not print the environment.
    $start = [Diagnostics.ProcessStartInfo]::new()
    $start.FileName = $env:ComSpec
    $start.Arguments = '/d /s /c ""{0}" >nul && set"' -f $vcvars
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    $start.RedirectStandardOutput = $true
    $start.RedirectStandardError = $true
    $process = [Diagnostics.Process]::Start($start)
    $stdout = $process.StandardOutput.ReadToEndAsync()
    $stderr = $process.StandardError.ReadToEndAsync()
    $process.WaitForExit()
    if ($process.ExitCode -ne 0) { throw "vcvars32 failed: $($stderr.GetAwaiter().GetResult())" }
    $lines = $stdout.GetAwaiter().GetResult() -split "`r?`n"
    $process.Dispose()
    foreach ($line in $lines) {
        if ($line -match '^([^=]+)=(.*)$') {
            [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], 'Process')
        }
    }
    $cmakeBin = Join-Path $vs 'Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin'
    $ninja = Join-Path $vs 'Common7/IDE/CommonExtensions/Microsoft/CMake/Ninja/ninja.exe'
    foreach ($tool in @("$cmakeBin/cmake.exe", "$cmakeBin/ctest.exe", $ninja)) {
        if (!(Test-Path -LiteralPath $tool)) { throw "Missing Visual Studio CMake tool: $tool" }
    }
    return @{ CMake = "$cmakeBin/cmake.exe"; CTest = "$cmakeBin/ctest.exe"; Ninja = $ninja }
}
function Run([string]$Exe, [string[]]$Arguments) {
    & $Exe @Arguments
    if ($LASTEXITCODE -ne 0) { throw "Command failed with exit ${LASTEXITCODE}: $Exe $($Arguments -join ' ')" }
}

$tc = Toolchain
$testBuild = Join-Path $root "$BuildDir/tests"
if ($Command -in @('test')) {
    Run $tc.CMake @('-S', "$root/tools/test-suite", '-B', $testBuild, '-G', 'Ninja',
        "-DCMAKE_MAKE_PROGRAM=$($tc.Ninja)", '-DCMAKE_BUILD_TYPE=Debug')
    $target = if ($Label -eq 'all') { 'aimp-tests' } else { "aimp-tests-$Label" }
    # Collect independent fixture diagnostics in one build before repairs.
    Run $tc.CMake @('--build', $testBuild, '--target', $target, '--parallel', "$Jobs", '--', '-k', '0')
    $report = Join-Path $testBuild ('results-' + (Get-Date -Format 'yyyyMMdd-HHmmss-fff') + '.xml')
    $testArgs = @('--test-dir', $testBuild, '--output-on-failure', '--no-tests=error',
        '--parallel', "$Jobs", '--output-junit', $report)
    if ($Label -ne 'all') { $testArgs += @('-L', "^$Label`$") }
    & $tc.CTest @testArgs
    $testExit = $LASTEXITCODE
    [ordered]@{ utc = [DateTime]::UtcNow.ToString('o'); label = $Label; exitCode = $testExit
        durationSeconds = [Math]::Round($watch.Elapsed.TotalSeconds,3); junit = $report
    } | ConvertTo-Json | Set-Content -LiteralPath "$testBuild/last-run.json" -Encoding utf8
    if ($testExit -ne 0) { throw "Offline tests failed (exit $testExit). See $report" }
}
if ($Command -in @('build')) {
    Run $tc.CMake @('-S', $root, '-B', "$root/$BuildDir", '-G', 'Ninja',
        "-DCMAKE_MAKE_PROGRAM=$($tc.Ninja)", '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON')
    # Keep Ninja's incremental dependency tracking and trust the exit code.
    # Never remove the output just to force a link.
    Run $tc.CMake @('--build', "$root/$BuildDir", '--parallel', "$Jobs")
    $dll = "$root/$BuildDir/xinput1_3.dll"
    if (!(Test-Path -LiteralPath $dll)) { throw 'Build succeeded but the expected DLL is missing.' }
}
Write-Host ("Completed {0} in {1:N2}s" -f $Command, $watch.Elapsed.TotalSeconds) -ForegroundColor Green

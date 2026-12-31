# Regenerate the per-level manifests the DLL carries (src/game/levels/*.inc, registry.inc).
#
#   .\tools\level-manifest\run_all.ps1            # build LevelManifest, read every installed COMMANDS.PAK, emit
#   .\tools\level-manifest\run_all.ps1 -Check     # same, into a temp dir; fail if src/game/levels differs
#   ... -GameRoot <another copy>                      # read the twin testbed's copy (hardlinks of the install)
# Session levels also get build\entities\<LEVEL>.jsonl and build\tracks\<LEVEL>.json (joined to
# tools\trigger-manifest\scene_tracks.json), which tools\trigger-manifest\generate.py reads.
#
# Read-only over the install: LevelManifest refuses an output path inside the game directory. JSON
# (one per level, ~0.1-0.6 MB, all facts incl. checkpoints and labels) goes to build\json; only the
# compact .inc tables are part of the source tree. Needs the cached CathodeLib under
# tools\door-manifest\bin (offline NuGet config, no package downloads). ~1 min for 36 levels.
param(
    [string]$GameRoot = 'C:\Program Files (x86)\Steam\steamapps\common\Alien Isolation',
    [string]$Dotnet = 'C:\Program Files\dotnet\dotnet.exe',
    [string]$Python = '',
    [switch]$Check
)
$ErrorActionPreference = 'Stop'
$repo = Resolve-Path (Join-Path $PSScriptRoot '..\..')
if (-not $Python) { $Python = Join-Path $repo '.tools\re-venv\Scripts\python.exe' }
if (-not (Test-Path $Python)) { $Python = 'C:\alien-company\.tools\re-venv\Scripts\python.exe' }
$build = Join-Path $PSScriptRoot 'build'
$json = Join-Path $build 'json'
& $Dotnet build (Join-Path $PSScriptRoot 'LevelManifest.csproj') -c Release --artifacts-path (Join-Path $build 'dotnet') --nologo -v q
if ($LASTEXITCODE) { throw "LevelManifest build failed ($LASTEXITCODE)" }
$exe = Get-ChildItem -Recurse -Filter LevelManifest.dll (Join-Path $build 'dotnet\bin') | Select-Object -First 1
$production = Join-Path $GameRoot 'DATA\ENV\PRODUCTION'
New-Item -ItemType Directory -Force -Path $json | Out-Null
# Session levels (policy.json) also get their whole script as entity records (build\entities\<LEVEL>.jsonl,
# ~30-90 MB each): the input of tools\trigger-manifest\generate.py for that level.
$entities = Join-Path $build 'entities'
New-Item -ItemType Directory -Force -Path $entities | Out-Null
$tracks = Join-Path $build 'tracks'
New-Item -ItemType Directory -Force -Path $tracks | Out-Null
$policy = Get-Content -Raw (Join-Path $PSScriptRoot 'policy.json') | ConvertFrom-Json
$sessions = @($policy.PSObject.Properties | Where-Object { $_.Name -notlike '_*' -and $_.Value.session } | ForEach-Object Name)
$failed = 0
foreach ($pak in Get-ChildItem -LiteralPath $production -Recurse -Filter COMMANDS.PAK -File) {
    $level = $pak.Directory.Parent.FullName.Substring($production.Length + 1).Replace('\', '_')
    $extra = if ($sessions -contains $level) { @('--entities', (Join-Path $entities "$level.jsonl"), '--tracks', (Join-Path $tracks "$level.json")) } else { @() }
    $line = & $Dotnet $exe.FullName $pak.FullName (Join-Path $json "$level.json") $level @extra 2>&1
    if ($LASTEXITCODE) { Write-Output "FAIL $level $line"; $failed++ } else { Write-Output "ok $level" }
}
if ($failed) { throw "$failed level(s) failed" }
if (-not $Check) { & $Python (Join-Path $repo 'tools\trigger-manifest\bodies.py') --join $tracks; if ($LASTEXITCODE) { throw "bodies.py failed ($LASTEXITCODE)" } }
$target = Join-Path $repo 'src\game\levels'
$out = if ($Check) { Join-Path $build 'check' } else { $target }
& $Python (Join-Path $PSScriptRoot 'emit_cpp.py') $json $out --report (Join-Path $build 'alien-choice.md')
if ($LASTEXITCODE) { throw "emit_cpp.py failed ($LASTEXITCODE)" }
& $Python (Join-Path $PSScriptRoot 'summarize.py') $json | Out-File -Encoding utf8 (Join-Path $build 'levels.md')
if ($Check) {
    $diff = @(Compare-Object (Get-ChildItem $target -Filter *.inc | ForEach-Object { $_.Name + ' ' + (Get-FileHash $_.FullName).Hash }) `
                             (Get-ChildItem $out -Filter *.inc | ForEach-Object { $_.Name + ' ' + (Get-FileHash $_.FullName).Hash }))
    if ($diff.Count) { $diff | Format-Table -AutoSize | Out-String | Write-Output; throw 'src\game\levels differs from the installed archives' }
    Write-Output 'src\game\levels matches the installed archives'
}

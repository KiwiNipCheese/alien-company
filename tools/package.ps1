# Builds the shippable zip, named with the version from src/core/version.h.
#
# The version is parsed out of the header rather than duplicated here, so the
# zip name, the string in aimp.log, and the status console can never disagree.

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)

# --- read the version from the single place it is defined ------------------
$verFile = Join-Path $root 'src\core\version.h'
$text = Get-Content $verFile -Raw
function Field($name) {
    if ($text -match "#define\s+$name\s+(\d+)") { return $Matches[1] }
    throw "could not find $name in version.h"
}
$version = "{0}.{1}.{2}" -f (Field 'AIMP_VERSION_MAJOR'), (Field 'AIMP_VERSION_MINOR'), (Field 'AIMP_VERSION_PATCH')
Write-Host "version $version" -ForegroundColor Cyan

# --- staging ---------------------------------------------------------------
$pkg = Join-Path $root 'dist\package'
$inner = Join-Path $pkg 'files'     # the player sees the launcher, the guide and CHANGES; everything else is in here
$dll = Join-Path $root 'build\xinput1_3.dll'

if (-not (Test-Path $dll))  { throw "build\xinput1_3.dll missing -- run tools\dev.ps1 build" }

Copy-Item $dll  (Join-Path $inner 'xinput1_3.dll')   -Force
# The shipped config is the current dist\aimp.ini; Together.bat and Solo.bat switch co-op on and off.
Copy-Item (Join-Path $root 'dist\aimp.ini') (Join-Path $inner 'aimp.ini') -Force
# dist\assets\player.aimpmesh is a model taken out of the game (tools\cathode_extract.py): never in the kit. Kits up to
# 0.9.8 had it; the copy they left in the staging folder goes.
$oldMesh = Join-Path $pkg 'player.aimpmesh'
if (Test-Path $oldMesh) { Remove-Item $oldMesh -Force }
# The tool that makes the full character models for the later levels on each player's own PC, from that PC's own game
# (tools/character-assets/Prepare.cs). Only the tool ships: the models it makes are the game's own files.
$prepare = Join-Path $root 'build\prepare-levels.exe'
if (-not (Test-Path $prepare)) { throw "build\prepare-levels.exe missing -- see tools\character-assets\README.md" }
Copy-Item $prepare (Join-Path $inner 'prepare-levels.exe') -Force

# The launcher (tools/launcher): built here with the C# compiler that every Windows has.
& (Join-Path $root 'tools\launcher\build.ps1') -Out (Join-Path $root 'build')
Copy-Item (Join-Path $root 'build\Alien Company.exe') (Join-Path $pkg 'Alien Company.exe') -Force

# Stamp the version where a human will actually see it.
$howto = Join-Path $pkg 'HOW-TO-PLAY.txt'
$body = Get-Content $howto -Raw
$body = [regex]::Replace($body, '(?m)^ALIEN: ISOLATION MULTIPLAYER.*$', "ALIEN: ISOLATION MULTIPLAYER  --  v$version")
$body = [regex]::Replace($body, '(?m)^={3,}$', ('=' * 45))
Set-Content $howto $body -Encoding ascii

# Also record it in the shipped ini, so a screenshot of the file identifies the build.
$ini = Join-Path $inner 'aimp.ini'
$iniBody = Get-Content $ini -Raw
if ($iniBody -match '(?m)^; build v[\d\.]+\s*$') {
    $iniBody = [regex]::Replace($iniBody, '(?m)^; build v[\d\.]+\s*$', "; build v$version")
} else {
    $iniBody = "; build v$version`r`n" + $iniBody
}
Set-Content $ini $iniBody -Encoding ascii

# What is new and which faults are known, in the player's words.
Copy-Item (Join-Path $root "dist\CHANGES-$version.txt") (Join-Path $pkg 'CHANGES.txt') -Force

# Only these files ship: anything else in the staging folder is a mistake (a game asset, a log, somebody's ini backup).
$ships = @('Alien Company.exe', 'HOW-TO-PLAY.txt', 'CHANGES.txt')
$ships += 'aimp.ini','Install.bat','Install.ps1','prepare-levels.exe','SetMode.ps1','Solo.bat','Together.bat','Report.bat',
    'THIRD-PARTY-NOTICES.txt','Uninstall.bat','Uninstall.ps1','xinput1_3.dll' | ForEach-Object { "files\$_" }
$extra = Get-ChildItem $pkg -Recurse -File | Where-Object { $ships -notcontains $_.FullName.Substring($pkg.Length + 1) }
if ($extra) { throw "not in the list of files that ship: $(($extra | ForEach-Object Name) -join ', ')" }
$missing = $ships | Where-Object { -not (Test-Path (Join-Path $pkg $_)) }
if ($missing) { throw "missing from the kit: $($missing -join ', ')" }

# --- zip -------------------------------------------------------------------
$outDir = Join-Path $root 'dist'
$zip = Join-Path $outDir "AlienIsolationMP-v$version.zip"
if (Test-Path $zip) { Remove-Item $zip -Force }
Compress-Archive -Path (Join-Path $pkg '*') -DestinationPath $zip -Force

# Drop older zips so nobody sends the wrong one by accident.
Get-ChildItem $outDir -Filter 'AlienIsolationMP-*.zip' |
    Where-Object { $_.FullName -ne $zip } |
    ForEach-Object { Write-Host "  removing stale $($_.Name)" -ForegroundColor DarkYellow; Remove-Item $_.FullName -Force }

Write-Host ""
Write-Host "packaged: $zip" -ForegroundColor Green
Get-ChildItem $pkg | Select-Object Name, @{n='KB';e={[math]::Round($_.Length/1KB)}} | Format-Table -AutoSize

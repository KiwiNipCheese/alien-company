# Alien: Isolation Multiplayer -- installer
#
# Locates the game through Steam's own registry key and library folder list, so
# it works regardless of which drive the game lives on.

$ErrorActionPreference = 'Stop'

function Write-Step($msg) { Write-Host "  $msg" }
function Write-Ok($msg)   { Write-Host "  [ok] $msg"   -ForegroundColor Green }
function Write-Bad($msg)  { Write-Host "  [!!] $msg"   -ForegroundColor Red }
function Write-Warn2($msg){ Write-Host "  [--] $msg"   -ForegroundColor Yellow }

Write-Host ""
Write-Host "Alien: Isolation Multiplayer -- installer" -ForegroundColor Cyan
Write-Host "========================================="
Write-Host ""

# --- locate Steam ----------------------------------------------------------
$steamPath = $null
foreach ($key in @('HKCU:\Software\Valve\Steam', 'HKLM:\SOFTWARE\WOW6432Node\Valve\Steam')) {
    try {
        $p = (Get-ItemProperty -Path $key -ErrorAction Stop)
        if ($p.SteamPath)    { $steamPath = $p.SteamPath;    break }
        if ($p.InstallPath)  { $steamPath = $p.InstallPath;  break }
    } catch {}
}

if (-not $steamPath) {
    Write-Bad "Could not find Steam in the registry."
    Write-Step "Run this script from inside your Alien Isolation folder instead,"
    Write-Step "or pass the path:  .\Install.ps1 -GameDir 'D:\path\to\Alien Isolation'"
    Read-Host "`nPress Enter to close"
    exit 1
}
$steamPath = $steamPath -replace '/', '\'
Write-Ok "Steam: $steamPath"

# --- collect every Steam library ------------------------------------------
$libraries = New-Object System.Collections.Generic.List[string]
$libraries.Add($steamPath)

$vdf = Join-Path $steamPath 'steamapps\libraryfolders.vdf'
if (Test-Path $vdf) {
    foreach ($m in [regex]::Matches((Get-Content $vdf -Raw), '"path"\s*"([^"]+)"')) {
        $libraries.Add(($m.Groups[1].Value -replace '\\\\', '\'))
    }
}

# --- find the game ---------------------------------------------------------
$gameDir = $null
foreach ($lib in $libraries) {
    $candidate = Join-Path $lib 'steamapps\common\Alien Isolation'
    if (Test-Path (Join-Path $candidate 'AI.exe')) { $gameDir = $candidate; break }
}

if (-not $gameDir) {
    Write-Bad "Alien: Isolation is not installed in any Steam library."
    Write-Step "Checked:"
    foreach ($lib in $libraries) { Write-Step "  $lib" }
    Read-Host "`nPress Enter to close"
    exit 1
}
Write-Ok "Game:  $gameDir"

# --- sanity checks ---------------------------------------------------------
$sysXinput = Join-Path $env:SystemRoot 'SysWOW64\xinput1_3.dll'
if (-not (Test-Path $sysXinput)) {
    Write-Bad "$sysXinput is missing."
    Write-Step "The mod forwards to that file. Install the DirectX End-User Runtime,"
    Write-Step "or verify the game files in Steam, then run this again."
    Read-Host "`nPress Enter to close"
    exit 1
}
Write-Ok "System xinput1_3.dll present"

$target = Join-Path $gameDir 'xinput1_3.dll'
if ((Test-Path $target) -and -not (Test-Path (Join-Path $gameDir 'aimp.ini'))) {
    Write-Bad "There is already an xinput1_3.dll here that this mod did not install."
    Write-Step "That is probably another mod. Move it aside first; refusing to overwrite it."
    Read-Host "`nPress Enter to close"
    exit 1
}

# --- install ---------------------------------------------------------------
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
try {
    Copy-Item (Join-Path $here 'xinput1_3.dll') $target -Force
} catch {
    Write-Bad "Copy failed -- is the game running? Close it and try again."
    Read-Host "`nPress Enter to close"
    exit 1
}
Write-Ok "Installed xinput1_3.dll"

$ini = Join-Path $gameDir 'aimp.ini'
$newIni = [IO.File]::ReadAllText((Join-Path $here 'aimp.ini'))
if (Test-Path $ini) {
    # Older builds shipped developer settings; replace the file, keep a backup
    # and the player name.
    $oldIni = [IO.File]::ReadAllText($ini)
    Copy-Item $ini "$ini.bak" -Force
    $m = [regex]::Match($oldIni, '(?im)^\s*name\s*=\s*([^\r\n;]*)')
    if ($m.Success -and $m.Groups[1].Value.Trim()) {
        $name = $m.Groups[1].Value.Trim()
        $newIni = [regex]::Replace($newIni, '(?im)^name\s*=[^\r\n]*', [System.Text.RegularExpressions.MatchEvaluator] { param($x) "name = $name" })
    }
    [IO.File]::WriteAllText($ini, $newIni)
    Write-Ok "Updated aimp.ini (previous copy: aimp.ini.bak)"
} else {
    [IO.File]::WriteAllText($ini, $newIni)
    Write-Ok "Installed aimp.ini"
}
Write-Step "Nothing to choose: whoever starts the game from Steam hosts, whoever uses Join Game is the friend."

# The other player is Taylor in every level. Thirteen levels do not have her (eight have no complete person at all: the other
# player would be arms and legs there). The tool copies her from this PC's own game into a folder of the mod's own
# (aimp-packages); no game file is changed. Part of the installation, without a question; done again only when the tool is newer.
$prepare = Join-Path $here 'prepare-levels.exe'
if (Test-Path $prepare) {
    $packages = Join-Path $gameDir 'aimp-packages'
    $madeBy = Join-Path $packages 'made-by.txt'
    $mark = (Get-FileHash $prepare -Algorithm SHA256).Hash
    $free = [math]::Round((Get-PSDrive -Name (Split-Path -Qualifier $gameDir).TrimEnd(':')).Free / 1GB, 1)
    Write-Host ""
    if ((Test-Path $madeBy) -and ([IO.File]::ReadAllText($madeBy).Trim() -eq $mark)) {
        Write-Ok "Character models are there already"
    } elseif ($free -lt 1.5) {
        Write-Warn2 "Your friend's character model needs 1.5 GB free on the game's drive while it is made; there are $free GB."
        Write-Warn2 "The mod works without it. Make room, then run Install.bat again."
    } else {
        Write-Step "Making your friend's character model from your own game files. This takes a few minutes the first time."
        & $prepare prepare $gameDir $packages
        if ($LASTEXITCODE) { Write-Warn2 "Not all levels could be prepared (see above). The mod still works; run Install.bat to retry." }
        else {
            Write-Ok "Character models ready"
            try { [IO.File]::WriteAllText($madeBy, $mark) } catch {}
        }
    }
}

Write-Host ""
Write-Host "Done." -ForegroundColor Green
Write-Host ""
Write-Host "  Start the game normally through Steam."
Write-Host "  The window title turns into a status readout when the mod is live."
Write-Host "  A log is written to:"
Write-Host "    $gameDir\aimp.log"
Write-Host ""
Write-Host "  To play together, read HOW-TO-PLAY.txt -- the important part is that"
Write-Host "  the person joining must have the game CLOSED when they click Join Game."
Write-Host ""
Read-Host "Press Enter to close"

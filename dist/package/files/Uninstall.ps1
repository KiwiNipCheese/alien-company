# Removes every file the mod installs. The game is left exactly as it was.
$ErrorActionPreference = 'SilentlyContinue'

$steamPath = $null
foreach ($key in @('HKCU:\Software\Valve\Steam', 'HKLM:\SOFTWARE\WOW6432Node\Valve\Steam')) {
    $p = Get-ItemProperty -Path $key
    if ($p.SteamPath)   { $steamPath = $p.SteamPath;   break }
    if ($p.InstallPath) { $steamPath = $p.InstallPath; break }
}
if (-not $steamPath) { Write-Host "Steam not found."; Read-Host "Press Enter"; exit 1 }

$libraries = @($steamPath)
$vdf = Join-Path $steamPath 'steamapps\libraryfolders.vdf'
if (Test-Path $vdf) {
    foreach ($m in [regex]::Matches((Get-Content $vdf -Raw), '"path"\s*"([^"]+)"')) {
        $libraries += ($m.Groups[1].Value -replace '\\', '\')
    }
}

foreach ($lib in $libraries) {
    $g = Join-Path $lib 'steamapps\common\Alien Isolation'
    if (Test-Path (Join-Path $g 'AI.exe')) {
        foreach ($f in @('xinput1_3.dll','aimp.ini','aimp.ini.bak','aimp-launcher.txt','aimp-crash.txt','aimp.log','aimp_proxy.txt','player.aimpmesh')) {
            $path = Join-Path $g $f
            if (Test-Path $path) { Remove-Item $path -Force; Write-Host "removed $f" }
        }
        # Logs the mod keeps: earlier runs (aimp.1.log ...), the rolling startup
        # trace, and the per-launch startup files older builds left behind.
        foreach ($pattern in @('aimp.*.log','aimp-startup*.log','aimp-relaunch-*.log','aimp-timeline*.log')) {
            Get-ChildItem -LiteralPath $g -Filter $pattern -File | ForEach-Object {
                Remove-Item -LiteralPath $_.FullName -Force; Write-Host "removed $($_.Name)"
            }
        }
        # The character models the installer made for the later levels (copies; no game file was changed).
        $packages = Join-Path $g 'aimp-packages'
        if (Test-Path -LiteralPath $packages) { Remove-Item -LiteralPath $packages -Recurse -Force; Write-Host "removed aimp-packages" }
        Write-Host ""
        Write-Host "Uninstalled from $g" -ForegroundColor Green
    }
}
Read-Host "Press Enter to close"

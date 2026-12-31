# Character assets

Makes the partner's character model out of your own copy of the game. Eight levels have no human of their own to show as the partner; for those this tool takes Nina Taylor from the levels that have her.

```powershell
CharacterAssets.exe prepare '<game folder>' '<game folder>\aimp-packages' [LEVEL,LEVEL...]
```

- Nothing in the game's `DATA` folder is changed. The mod gives the game the packages instead of the installed files (`src/game/level_package.h`).
- A package keeps only what differs from the installed files (`LevelOverlay.cs`, `src/game/level_overlay.cpp`), about 11 MB a level.
- Running it again skips packages that still match the installed files.
- **The packages contain game assets.** Every PC makes its own. Don't share them and don't commit them.

## Build

It needs .NET 10 and [CathodeLib](https://github.com/OpenCAGE/CathodeLib) in `work\CathodeLib`, with `cathodelib-append.patch` applied to it.

```powershell
dotnet publish tools/character-assets/CharacterAssets.csproj -c Release -r win-x64 --self-contained true `
  -p:PublishSingleFile=true -p:IncludeNativeLibrariesForSelfExtract=true -p:EnableCompressionInSingleFile=true
```

`CharacterAssets.exe self-test` checks the tool on files it makes itself.
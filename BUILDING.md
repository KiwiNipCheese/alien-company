# Building from source

You only need this if you want to change the mod or check it yourself. To play, take the zip from the [latest release](../../releases/latest).

## What you need

- Windows 10 or 11
- Visual Studio 2022 or newer with **Desktop development with C++** (the mod is a 32-bit DLL)
- CMake and Ninja (both come with Visual Studio)

## Build the mod

```powershell
.\tools\dev.ps1 build
```

The result is `build\xinput1_3.dll`. Alien: Isolation loads it from its own folder. The release zip also contains the settings file `aimp.ini` and the installer, so the easiest way to try your own build is to install a release and then replace the DLL.

## Run the offline tests

```powershell
.\tools\dev.ps1 test
```

These don't need the game.

## What else is in here

- `src\net`: the connection between the two games, and what is sent
- `src\game`: everything that touches the game itself
- `src\game\levels` and the `*_catalog.h` files: tables made by the tools from the game's own levels
- `tools\launcher`: the Alien Company window
- `tools\character-assets`: makes the partner's character model from your own copy of the game. It needs [CathodeLib](https://github.com/OpenCAGE/CathodeLib) in `work\CathodeLib`.

There are no game files in this repository. Please don't add any in a pull request.

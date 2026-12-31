# Alien Company

Two-player co-op for Alien: Isolation. **Public beta.**

My friend and I wanted to play Alien: Isolation together, so now you can. Alien Company is a free mod for the original PC game that puts a second player into the campaign.

## Download

Get the zip from the [latest release](../../releases/latest). Don't take the "Source code" files: they don't contain the mod.

## Discord

[Join the Discord](https://discord.gg/6WzDQnvuBp) to find someone to play with, ask for help or follow new versions.

## What it does

- You see each other as real, animated characters: walking, crouching, climbing into vents, hiding in lockers, using terminals.
- One Alien hunts both of you. It can go for either of you, and it can drag your friend out of a locker while you watch.
- Working Joes, people, doors, lifts, puzzles and story scenes are shared.
- Key items and weapons are shared. Ammo, medkits and crafting parts are your own, and you can hand them over.
- If one of you goes down, the other can bring them back at a save station. If you both go down, the last save loads and you go on together.
- Ping things for each other, and see your friend in their own colour on the motion tracker.

## What you need

- The Steam version of Alien: Isolation on both PCs, and each other as Steam friends
- The same version of the mod on both PCs
- A campaign save on the host's PC, or start a new game together

## How to start

1. Both of you: close the game, unpack the zip, open `Alien Company.exe` and click **Install**.
2. Host: start the game from Steam and load your save.
3. Friend: keep the game closed, right-click the host in your Steam friends list and choose **Join Game**.

## Read this before you install

- **This is a beta.** It has had a lot of automated testing, but only a few people have played it. Expect bugs.
- **The later missions are barely tested.** The whole campaign is open to two players, but missions 11 to 18 have only been tried in automated tests. Missions 2 to 10 have been played by real people.
- **Your saves are backed up when you install,** and each time you open Alien Company. Starting a new co-op game overwrites the host's own campaign; on the page **Saves** you can get it back.
- **Windows may show a blue "Windows protected your PC" box** the first time you open the launcher, because the files aren't signed. Click **More info**, then **Run anyway**. Only download the mod from this page.
- **The mod sends its logs and copies of the host's co-op saves to the friend you play with,** to help find bugs. The logs contain Steam IDs and folder names, and can include your last few games with other people. To turn this off, set `logs = 0` and `saves = 0` under `[share]` in `aimp.ini`.
- **Only play with people you trust.** While you host, anyone on your Steam friends list can join without you being asked, and your friend's game loads the save your PC sends it.
- It's for two players, not more.

## Stuck?

Ctrl+F5 takes you to your friend and Ctrl+F9 gets a downed player back up. The rest is in the [guide](HOW-TO-PLAY.txt).

## Found a bug?

Click **Make a bug report** in Alien Company on both PCs, then [open an issue](../../issues/new/choose) and attach both files. Steam IDs, names and PC names are removed from them. Please don't attach saves or raw log files.

## Source code

Everything is here, so you can check what the mod does or build it yourself: see [BUILDING.md](BUILDING.md).

## Legal

This is an unofficial fan mod. It isn't connected to or endorsed by the makers or owners of Alien: Isolation. It contains no game files, so you need your own copy of the game. Credits for the open-source work it uses are in [THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt).

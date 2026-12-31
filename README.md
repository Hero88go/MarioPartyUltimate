<p align="center">
  <img src="docs/logo.png" alt="Mario Party Ultimate" width="480">
</p>

<p align="center">
  <b>Mario Party 1, 2 and 3 in one PC game, with Rollback netplay.</b>
</p>

<p align="center">
  <a href="https://discord.gg/3Y3UDsMjJf"><b>Join the Discord</b></a> &nbsp;|&nbsp;
  <a href="../../releases/latest"><b>Download</b></a> &nbsp;|&nbsp;
  <a href="#getting-started"><b>Getting started</b></a> &nbsp;|&nbsp;
  <a href="#credits"><b>Credits</b></a>
</p>

> **This is a fork of [FuzzynessUK/MarioPartyUltimate](https://github.com/FuzzynessUK/MarioPartyUltimate) that adds Predict Ahead.**
> The extra frames of a high frame rate are drawn on from the newest frame, not between the last two, so what you do shows sooner.
> Turn it on in **Options > Graphics > In-between Frames**. It plays online with the normal v1.0.5,
> and **Check for Updates** gets new versions of this fork.
>
> **[Download for Windows](../../releases/latest/download/MPU-v1.0.5.1-Windows.zip)**, unpack it, start `MarioPartyUltimate.exe` and choose your own three ROMs.
>
> **[Download for Android](../../releases/download/v1.0.5.2-android/MPU-v1.0.5.2-Android.apk)** (64-bit phones, Android 9 or newer, Vulkan): open it
> on the phone, allow the install, and choose your own three ROMs. Phones and PCs play online together.

Every board, minigame and character from the three Nintendo 64 games, playable together in one game. It runs natively on
Windows and Linux, not in an emulator.

**You need your own ROMs of all three games (USA versions).** No ROM or game files are included. This is an unofficial fan
project, not connected with or endorsed by Nintendo or Hudson Soft.

## Features

### Boards
- **All 20 party boards:** 8 from Mario Party, 6 from Mario Party 2 and 6 from Mario Party 3. The Mario Party and
  Mario Party 2 boards keep their own intros, events and endings.
- **Mario Party 3's items on every board,** and Mario Party 2's too. Choose one game's items, both, or your own list.
- **Hidden blocks on every board:** Mario Party 3's, Mario Party's, or both.
- **Added spaces:** put Battle, Bowser, Chance Time, Game Guy, Item and Bank Spaces or a shop on Mario Party boards, and
  Mario Party's Mushroom and Mini-Game Spaces on the others.
- **Choose your Boo, Bowser and Chance Time:** each can be the one from the game you like best.
- **Handicap stars,** bonus stars on or off, 10 to 50 turns, and faster movement, maps and messages.
- **A save every turn,** if you like: load one of your last five parties and carry on, offline or online.

### Minigames
- **188 minigames** from the three games, mixed on every board or picked from your own list.
- **Free Play:** any minigame, any time.
- **Tournament:** a set number of rounds, with points and rules for who picks.
- **Play All Minigames:** every one of them, one after the other.
- **Speedrun:** every minigame against the clock on Easy, Normal or Hard, each with its own online leaderboard.

### Characters
- **Eight characters everywhere.** Waluigi and Daisy also play on the Mario Party and Mario Party 2 boards and in their
  minigames.
- **Costumes:** Mario Party 2's board costumes for everyone, with new ones for Waluigi and Daisy.
- **Several players can be the same character** in different costumes.

### Online play
- **Up to four players,** with rollback in minigames for quick controls.
- **Golf Mode on boards:** on your own turn, your buttons have no delay.
- **Room codes:** host a room and send the code to your friends. There is no public room list.
- **Bring a friend:** two or more people can play online from the same PC.
- **Everything works online:** parties, saved parties, Free Play, Tournament, Play All Minigames and Mario Party 3's Duel Mode.
  Only the Speedrun is offline.
- **Streamer Mode** hides the room code, and you decide who joins.

### On your PC
- **Widescreen,** high resolutions and high frame rates.
- **Controllers for four players,** each with their own buttons. GameCube controller adapters work too.
- **Built-in updates:** the game tells you when there is a new version and installs it.

## Getting started

1. Download the game from the [latest release](../../releases/latest), the `.zip` for Windows or the `.tar.gz` for Linux, and
   unpack the whole folder.
2. Start `MarioPartyUltimate.exe`, or `MarioPartyUltimate` on Linux. If Windows doesn't know the program, choose
   **More info**, then **Run anyway**.
3. Choose your own ROMs of *Mario Party*, *Mario Party 2* and *Mario Party 3* (USA, `.z64`, `.n64` or `.v64`).
4. Press **Party**, **Minigames** or **Online**. The first start takes longer, as it prepares Mario Party's boards.

You need Windows 10 or 11 (64-bit), or 64-bit Linux as new as Ubuntu 22.04 with a Vulkan driver. For online play,
everybody needs the same version. Windows and Linux players can play together.

**Controller not working?** Open **Controls**, choose **Assign Players** and press a button on your controller to set it as
**Player 1**. If more people play on the same PC, each of them then presses a button in turn.

## What the game sends

- **Updates:** at the start it asks GitHub if there is a new version.
- **Online play:** the players' PCs connect to each other directly. The game never shows anybody's IP address. To find each
  other, they pass encrypted messages through [ntfy.sh](https://ntfy.sh) and ask a public server of Google or Cloudflare
  for their own address. Nothing stays open after you leave a room or a match.
- **Leaderboard:** a time is only sent when you choose to send it: the name you typed, the character and the time.
- **Crash reports** stay on your PC. You can send them to us if you like.

## Found a bug or have suggestions?

Tell us on the [Discord](https://discord.gg/3Y3UDsMjJf): For bugs what happened, on which board or in which minigame, with a picture
or video if you can. If the game closed by itself, add the newest `crash-....txt` from `%LOCALAPPDATA%\MarioPartyUltimate`.
On Linux your settings and saves are in `~/.config/MarioPartyUltimate`.

## Building it yourself

See [BUILDING.md](BUILDING.md).

## Credits

Mario Party Ultimate is made by **Fuzzyness**, with [Claude Code](https://claude.com/claude-code).

It is built on the work of others:

- **[Rainchus](https://github.com/Rainchus)**: a lead contributor to the Mario Party 1, 2 and 3 decompilations this
  project relies on, and author of [MarioParty3-Recomp](https://github.com/Rainchus/MarioParty3-Recomp), the first
  recompilation of Mario Party 3.
- **[n64hub](https://github.com/n64hub)** (AmazingAlek, Fridolin86, clintosfan and contributors):
  [Mario Party 3: Recompiled](https://github.com/n64hub/mario-party-3-recomp), which this project started from,
  [Mario Party: Recompiled](https://github.com/n64hub/mario-party-recomp),
  [Mario Party 2: Recompiled](https://github.com/n64hub/mario-party-2-recomp) and
  [mario-party-engine](https://github.com/n64hub/mario-party-engine), whose netplay the online play is built on.
- **The Mario Party decompilation teams** ([mariopartyrd](https://github.com/mariopartyrd)), including Rainchus,
  PartyPlanner64, zestydevy, mrshigure, M0liusX and Mr-Wiseguy.
- **[N64Recomp](https://github.com/N64Recomp/N64Recomp)**,
  [N64ModernRuntime](https://github.com/N64Recomp/N64ModernRuntime) and
  [RecompFrontend](https://github.com/N64Recomp/RecompFrontend): Mr-Wiseguy and contributors.
- **[RT64](https://github.com/rt64/rt64)**, the renderer: Dario and contributors.
- **[Dolphin](https://github.com/dolphin-emu/dolphin)**, the GameCube and Wii emulator: how the GameCube controller adapter
  is read comes from its source code.
- **Lilita One**, the menu font: Juan Montoreano, and **Fredoka**, the players' names on the boards: The Fredoka Project
  Authors (both SIL Open Font License).
- **PromptFont**, the controller button icons (SIL Open Font License), and **[SDL](https://github.com/libsdl-org/SDL)**,
  controllers, sound and windows.

The custom Waluigi and Daisy costumes were inspired by:

- **DarkDiddyKong**: the Waluigi and Daisy costume sheets.
- **Tiquono**: the Mystery Land Waluigi model.

Mario Party 1, 2 and 3 were developed by Hudson Soft and published by Nintendo.

## License

GPL-3.0, see [LICENSE](LICENSE). The projects above keep their own licenses.

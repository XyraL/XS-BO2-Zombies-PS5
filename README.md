<h1 align="center">Black Ops II Zombies Mod Menu for PS5 (BO2)</h1>

<p align="center">A <strong>Black Ops II Zombies</strong> mod menu for jailbroken <strong>PS5</strong> consoles. Send one file from your PC, start Zombies, open the menu.</p>

<p align="center">
  <a href="https://github.com/XyraL/XS-BO2-Zombies-PS5/releases"><img src="https://img.shields.io/github/v/release/XyraL/XS-BO2-Zombies-PS5?include_prereleases&style=flat-square&color=00d6ff&label=release" alt="Latest release"></a>
  <img src="https://img.shields.io/badge/PS5%20firmware-14.40%20to%2014.42-55dcff?style=flat-square" alt="PS5 firmware 14.40 to 14.42">
  <img src="https://img.shields.io/badge/BO2-PPSA34502%20%7C%201.10%20and%201.11-a889ff?style=flat-square" alt="Black Ops II PPSA34502 versions 1.10 and 1.11">
  <img src="https://img.shields.io/badge/mode-Zombies%20only-30d158?style=flat-square" alt="Zombies only">
  <a href="https://discord.gg/XRURAw4TM2"><img src="https://img.shields.io/badge/support-discord-5865F2?style=flat-square" alt="Support on Discord"></a>
</p>

<p align="center">
  <a href="https://github.com/XyraL/XS-BO2-Zombies-PS5/releases">Download</a> &nbsp;·&nbsp;
  <a href="https://xyralscripts.dev/xs-bo2-zombies-ps5">Website</a> &nbsp;·&nbsp;
  <a href="#how-to-inject-it">How to inject it</a> &nbsp;·&nbsp;
  <a href="#controls">Controls</a> &nbsp;·&nbsp;
  <a href="#problems">Problems</a> &nbsp;·&nbsp;
  <a href="https://discord.gg/XRURAw4TM2">Discord</a>
</p>

---

Hells Vengeance v2, running on the native PS5 version of Black Ops II.

> [!WARNING]
> **Offline only.** Stay signed out of PSN. Modding online can get your account or console banned.

## What it supports

| | |
|---|---|
| **PS5 firmware** | 14.40 to 14.42. Others are untested |
| **Game** | Call of Duty: Black Ops II (native PS5 version), `PPSA34502` |
| **Game version** | 1.10 (`01.010.000`) and 1.11 (`01.011.000`). Nobody has confirmed 1.11 yet |
| **Mode** | Zombies |

To check your version, highlight the game, press **Options** and choose **Information**. Not every option has been tested.

## How to inject it

You need a jailbroken PS5 with **kstuff** and an ELF loader on port `9021`, and a PC on the same network.

1. Download `xyral-bo2-zm-v0.2.elf` from [Releases](https://github.com/XyraL/XS-BO2-Zombies-PS5/releases).
2. **Close Black Ops II.**
3. Send the file to your PS5's IP address, port `9021`, with [XyraL Toolbox](https://github.com/XyraL/XS-Toolbox/releases) or NetCat GUI.
4. Wait for **"XyraLScripts BO2 v0.2 ready"**.
5. Open Black Ops II and go into **Zombies within 5 minutes**.
6. Wait for **"XyraLScripts loaded"**, then start a match.
7. Press **L2 + R3**.

![NetCat GUI](docs/netcat-gui.png)

Send it again each time you want to play with the menu.

## Controls

| Button | |
|---|---|
| L2 + R3 | Open |
| D-pad up / down | Move |
| Square | Select |
| Circle | Back or close |

## What's in the menu

| | |
|---|---|
| **Main Mods** | Godmode, unlimited ammo, score, third person, invisible, save and load position, field of view, health |
| **Weapons** | Weapons, Pack-a-Punch, camos, Origins staffs, modded guns and bullets |
| **Perks and Power Ups** | Any of them |
| **Zombies** | Kill all, freeze, speed, headless, crawlers, spawns, drops |
| **Game Settings** | Gravity, super jump, super speed, doors, power, round editor, time scale, gun game |
| **Costs** | Mystery box, doors, debris |
| **Teleports** | Spots on each map |
| **Forge** | Models, stairs, platforms, bunkers |
| **Players** | Options for one player or everyone |
| **More** | Fun Mods, Models, Messages, Aimbot |
| **Menu Settings** | Themes, colours, scroller, position |

## Problems

| What you see | Fix |
|---|---|
| Can't connect | Check the IP address and that your ELF loader is running on port 9021 |
| No message on the PS5 | Restart the ELF loader and send it again |
| "Already running" | Just open Zombies |
| "Timed out waiting for BO2 Zombies" | Send it again and open Zombies within 5 minutes |
| "Already hooked" | Close Black Ops II, then send it again |
| "The menu could not be loaded. The game was not changed." | Close Black Ops II and send it again. If it stays, send me `/data/DeadOps/log.txt` |
| "The game could not be changed and may be damaged now." | Close Black Ops II, then send it again |
| "The menu's scripts are not in this game version." | Your game version isn't supported. Send me `/data/DeadOps/log.txt` |
| An older or different menu opens | Delete `/data/DeadOps/t6_zm/_clientids.gsc` from the PS5 |

Script errors and anything else: [open an issue](https://github.com/XyraL/XS-BO2-Zombies-PS5/issues) with the map, the option and `/data/DeadOps/log.txt`.

## Build

See [BUILDING.md](docs/BUILDING.md).

## Credits

Original menu: Hells Vengeance v2 by AlexibuscusGaming, PS4 port by LIGERO / ByGrEk. The loader is based on [BO2-PS5-Mod-Menu](https://github.com/TheRealRetro/BO2-PS5-Mod-Menu) by TheRealRetro. Everything else is in [NOTICE.md](NOTICE.md).

The loader is [GPL-3.0](LICENSE). The menu script belongs to its author. Not affiliated with Activision, Treyarch or Sony.

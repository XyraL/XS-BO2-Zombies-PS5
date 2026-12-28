<h1 align="center">Black Ops II Zombies Mod Menu for PS5 (BO2)</h1>

<p align="center">A <strong>Black Ops II Zombies</strong> mod menu for jailbroken <strong>PS5</strong> consoles. Send one file from your PC with NetCat GUI, start Zombies, open the menu.</p>

<p align="center">
  <a href="https://github.com/XyraL/XS-BO2-Zombies-PS5/releases"><img src="https://img.shields.io/github/v/release/XyraL/XS-BO2-Zombies-PS5?include_prereleases&style=flat-square&color=00d6ff&label=release" alt="Latest release"></a>
  <img src="https://img.shields.io/badge/PS5%20firmware-14.40-55dcff?style=flat-square" alt="PS5 firmware 14.40">
  <img src="https://img.shields.io/badge/BO2-PPSA34502%20%7C%2001.010.000-a889ff?style=flat-square" alt="Black Ops II PPSA34502 version 01.010.000">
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

This is an older Zombies menu, Hells Vengeance v2, updated to run on the native PS5 version of Black Ops II. XyraLScripts takes older jailbreak mods and gets them working on current PS5 firmware and game versions.

> [!WARNING]
> **Offline only.** Stay signed out of PSN and don't take this into online lobbies. Modding online can get your account or console banned.

> [!NOTE]
> **v0.1 is the first release.** The menu loads and works in a match on firmware 14.40. Not every map and option has been tested yet, so please [report](https://github.com/XyraL/XS-BO2-Zombies-PS5/issues) anything that doesn't work.

## What it supports

| | Supported | Notes |
|---|---|---|
| **PS5 firmware** | 14.40 | The only firmware it has been tested on. Others are untested. |
| **Game** | Call of Duty: Black Ops II (PS5) | The native PS5 version, not the PS4 or PS3 one |
| **Title ID** | `PPSA34502` | |
| **Game version** | `01.010.000` only | The loader checks the game first and leaves other versions alone |
| **Mode** | Zombies | Not Multiplayer or Campaign |
| **Play** | Offline | |

To check your game version, highlight Black Ops II on the PS5 home screen, press **Options** and choose **Information**.

## What you need

- A jailbroken PS5 with **kstuff** running
- An **ELF loader listening on port 9021**. Tested with nexHEN.
- Black Ops II `PPSA34502` on version `01.010.000`
- A Windows PC on the same network as the PS5
- **NetCat GUI** on the PC

NetCat GUI isn't included here because it's someone else's program. Any tool that sends a file to an IP address and port will work too. Be careful where you download it, since there are fake copies around.

## How to inject it

1. Download `xyral-bo2-zm-v0.1.elf` from [Releases](https://github.com/XyraL/XS-BO2-Zombies-PS5/releases).
2. Jailbreak your PS5 and make sure your ELF loader is running.
3. **Close Black Ops II** if it's open.
4. Open NetCat GUI on your PC and fill it in:

   ![NetCat GUI with the PS5 IP address, port 9021 and the .elf file filled in](docs/netcat-gui.png)

   - **IP address:** your PS5's IP. Find it on the PS5 under **Settings > Network > Connection Status > View Connection Status**.
   - **Port:** `9021`
   - **File:** drag `xyral-bo2-zm-v0.1.elf` into the window, or press `...` and pick it.
5. Click **Inject Payload**. NetCat GUI says **Done** once the file is sent.
6. Wait for this message on the PS5: **"XyraLScripts BO2 v0.1 ready"**.
7. Open Black Ops II and go into **Zombies within 5 minutes**.
8. Wait for **"XyraLScripts loaded"**, then start a match. A solo match on **Town** is a good first test.
9. Hold **L2** and press **R3** to open the menu.

Nothing is installed and your game files aren't changed. Inject it again each time you want to play with the menu.

## Controls

| Button | Action |
|---|---|
| **L2 + R3** | Open the menu |
| **D-pad up / down** | Move |
| **Square** | Select |
| **Circle** | Back, or close the menu |

These are for the default button layout.

## What's in the menu

- **Main Mods:** godmode, unlimited ammo, score, third person, invisible, save and load position, field of view, health
- **Weapons:** weapon list, Pack-a-Punched guns, camos, Origins staffs, modded guns and bullets, bullet effects
- **Perks and Power Ups:** give yourself any of them
- **Zombies:** kill all, freeze, speed, headless, crawlers, disable spawns, drops
- **Game Settings:** gravity, super jump, super speed, open all doors, turn on power, round editor, time scale, gun game
- **Costs:** mystery box, doors and debris
- **Teleports:** spots on each map
- **Forge:** spawn models, stairs, platforms, bunkers and more
- **Fun Mods, Models, Messages and Aimbot**
- **Players:** options for one player or everyone in your match
- **Menu Settings:** themes, colours, scroller, position

## Problems

| What you see | What to do |
|---|---|
| NetCat GUI can't connect | Check the IP and that the PC and PS5 are on the same network. Make sure the ELF loader is running and the port is 9021. |
| **Done** in NetCat GUI but no message on the PS5 | Restart the ELF loader and send the file again |
| "Already running" | It's already loaded. Just open Zombies. |
| "Timed out waiting for BO2 Zombies" | Zombies wasn't opened within 5 minutes. Inject it again. |
| "Already hooked" | Close Black Ops II, then inject again |
| "Game code can't be changed" or "not patching" | Your game version or firmware probably isn't supported. Check the table above. |
| An older or different menu opens | Delete `/data/DeadOps/t6_zm/_clientids.gsc` from the PS5. A compiled script there replaces the built-in menu. |
| The match ends with a script error | [Open an issue](https://github.com/XyraL/XS-BO2-Zombies-PS5/issues) with the map, the option you used and the error text |

PS5 messages from this loader start with `[DeadOps]`, the project it's based on. It writes a log to `/data/DeadOps/log.txt`. Please attach it when you report a problem.

## Building it yourself

The full source is here: the loader in `src/` and the menu script in `menu/`. See [docs/BUILDING.md](docs/BUILDING.md).

## Credits

- **AlexibuscusGaming** — Hells Vengeance v2, the original menu
- **LIGERO / ByGrEk** — PS4 port of the menu
- **[ItsJokerZz](https://github.com/ItsJokerZz/DeadOps)** — DeadOps
- **[TheRealRetro](https://github.com/TheRealRetro/BO2-PS5-Mod-Menu)** — the PS5 loader this one is based on
- **[xensik](https://github.com/xensik/gsc-tool)** — gsc-tool, the script compiler
- **[ps5-payload-dev](https://github.com/ps5-payload-dev/sdk)** — PS5 payload SDK
- **XyraLScripts** — PS5 14.40 support and this version of the menu

## License

The loader is [GPL-3.0-or-later](LICENSE). The menu script belongs to its original authors. See [NOTICE.md](NOTICE.md).

Not affiliated with Activision, Treyarch or Sony. No game files are included. Use it at your own risk.

# Licences and origins

| Part | Licence | Origin |
|---|---|---|
| `src/`, `build.sh` | GPL-3.0-or-later, see [LICENSE](LICENSE) | Based on [BO2-PS5-Mod-Menu](https://github.com/TheRealRetro/BO2-PS5-Mod-Menu) by TheRealRetro, commit `d41c0912cfac8244129766598913510c00df3657`. Modified by XyraLScripts, 2026. |
| DeadOps, which that loader is based on | MIT, see [licenses/DeadOps-MIT.txt](licenses/DeadOps-MIT.txt) | [DeadOps](https://github.com/ItsJokerZz/DeadOps), Copyright (c) 2026 ItsJokerZz |
| `menu/xyral_zm.gsc` | No licence was included with the original | Hells Vengeance v2 by AlexibuscusGaming, PS4 port by LIGERO / ByGrEk, changed by XyraLScripts |

The scripts are compiled with [gsc-tool](https://github.com/xensik/gsc-tool) by xensik. The loader uses the [PS5 payload SDK](https://github.com/ps5-payload-dev/sdk).

The GPL licence in this repository does not cover the menu script, which belongs to its original authors. If you
are one of them and want something changed or removed, please open an issue.

The way the menu gets into game version 1.11, by changing the game's own list of scripts, was first shown by
SPOMEN (aban-waleed), and on PS5 by Jiggy Menu PS5 and stilton2's custom maps. The code for it here
(`src/swap.h`, `src/records.h`) is our own.

Changes to the loader are listed at the top of `src/main.c`. Changes to the menu script are marked `[XYRAL]`.

Black Ops II game files are not part of this project.

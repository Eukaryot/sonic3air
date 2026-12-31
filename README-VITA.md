# Sonic 3 A.I.R. for PlayStation Vita - beta-4 (sceGXM version)

This is a modified version of [Sonic 3 A.I.R.](https://github.com/Eukaryot/sonic3air) by Eukaryot, based on the [Vita port](https://github.com/v-atamanenko/sonic3air), whose last release was beta-2. Changes made in December 2026:
- Native sceGXM renderer instead of vitaGL, including the xBRZ and HQx screen filters and background blur
- Merged with the current upstream version
- Many performance optimizations, aiming for 60 FPS in all stages
- Optional debug menu to start any stage
- Shaders are already compiled, so `libshacccg.suprx` is not needed any more
- Mods can be used without crashes, also as `.zip` files

This is a test version. It is not an official release, so please don't report problems with it to the original developers.

## Installation

1. Install [FdFix](https://github.com/TheOfficialFloW/FdFix/releases/) by copying `fd_fix.skprx` to `ur0:tai/` and adding the line `ur0:tai/fd_fix.skprx` below `*KERNEL` in `ur0:tai/config.txt`. **Skip this step if you use the rePatch plugin**, as it does the same and they may conflict.
2. Extract `sonic3air-vita-data.zip` into `ux0:data/sonic3air/`. Afterwards, there should be a file `ux0:data/sonic3air/data/scripts.bin`.
3. Copy your own, legally obtained Sonic 3 & Knuckles ROM to `ux0:data/sonic3air/Sonic_Knuckles_wSonic3.bin`. See [sonic3air.org](https://sonic3air.org/) for how to get it. The ROM is not included, please don't ask for it.
4. Install `sonic3air.vpk`.

If you already use an older Vita version of the game: this one replaces it, so make a backup of `ux0:data/sonic3air/` first.

## Good to know

- Screen filter, background blur and renderer are in Options > Display. **Overclocking is only needed for xBRZ or HQx.** With the default Pixel filter, the game runs at 60 FPS at Sony's standard clock speeds.
- To start any stage directly, create an empty file `ux0:data/sonic3air/debugmenu.enable`. This adds an entry to the main menu; left / right selects the stage, triangle the character.
- Mods go into `ux0:data/sonic3air/savedata/mods/`, either as folders or as `.zip` files.
- `libshacccg.suprx` is not needed any more, except for the vitaGL fallback.
- Drop Dash, Super Peel-Out, Debug Mode and some other features have to be unlocked with achievements, like in the original.
- Ghost Sync and the update check are not available.

## Reporting problems

Please include: Vita model, stage and character, screen filter and renderer, and what happened. For crashes, also the newest `psp2core-...` file from `ux0:data/`.

## Credits

- [Eukaryot](https://github.com/Eukaryot/) and [contributors](https://github.com/Eukaryot/sonic3air?tab=readme-ov-file#contributors) for Sonic 3 A.I.R.
- [v-atamanenko](https://github.com/v-atamanenko), [MDashK](https://github.com/MDashK) and [Rinnegatamante](https://github.com/Rinnegatamante/) for the original Vita port
- [Brandonheat8](https://github.com/Brandonheat8) for the LiveArea assets
- [once13one](https://github.com/once13one/), who is linked in the original Vita port's README and may have contributed to it
- sceGXM renderer and optimizations made with the help of Claude

## License

GNU General Public License, version 3 or later, see [LICENSE](LICENSE). The complete source code belongs to every release.

Sonic 3 A.I.R. is a non-profit fan game project, and is not affiliated in any way with SEGA or Sonic Team. Sonic the Hedgehog is a trademark of SEGA.

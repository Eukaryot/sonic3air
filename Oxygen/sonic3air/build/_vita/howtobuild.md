# Building for PlayStation Vita

You need Linux, CMake, Ninja, and a [VitaSDK](https://vitasdk.org/) installation including SDL2, vitaGL, vitaShaRK, SceShaccCgExt, math-neon and taiHEN. Everything else is bundled.

1. Build the game:
```
cd Oxygen/sonic3air/build/_vita
cmake -S. -Bbuild -GNinja -DCMAKE_BUILD_TYPE=Release
ninja -C build
```
This creates `build/sonic3air.vpk`. Limit the number of jobs (e.g. `ninja -C build -j3`) if you have less than 16 GB of RAM.

2. Build the PC tool, and use it to create the game data. This needs your own Sonic 3 & Knuckles ROM:
```
cmake -Shosttool -Bbuild-host -GNinja
ninja -C build-host
./make-gamedata.sh /path/to/your/rom.bin
```
This creates `build-data/sonic3air-vita-data.zip`, which has to be extracted into `ux0:data/sonic3air/`. It does not contain the ROM.

See [README-VITA.md](../../../../README-VITA.md) for how to install everything.

## Notes
- Rendering uses sceGXM directly, see `oxygen/drawing/gxm` and `oxygen/rendering/gxm`. Creating the file `ux0:data/sonic3air/use_vitagl` switches to vitaGL with the software renderer.
- The VPK includes the compiled shaders from the `gxp` folder. After changing `GxmShaders.h`, the Vita compiles changed shaders itself (this needs `libshacccg.suprx`) and stores them in `ux0:data/sonic3air/shadercache`; use `update-shaders.sh` to take them over into the VPK.
- Creating the file `ux0:data/sonic3air/debugmenu.enable` adds an entry to the main menu to start any stage directly.

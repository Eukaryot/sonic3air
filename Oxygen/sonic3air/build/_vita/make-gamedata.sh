#!/bin/bash
# Creates the game data archive for the Vita, using the PC tool (see howtobuild.md). Usage: make-gamedata.sh <Sonic 3 & Knuckles ROM>
set -eu
[ $# = 1 ] && [ -f "$1" ] || { echo "Usage: $0 <Sonic 3 & Knuckles ROM>"; exit 1; }
ROM=$(realpath "$1"); VITA=$(cd "$(dirname "$0")" && pwd); OXYGEN=$(realpath "$VITA/../../..")
[ -x "$VITA/build-host/s3air_host" ] || { echo "The PC tool is not built yet, see howtobuild.md"; exit 1; }
OUT=$VITA/build-data; STAGE=$OUT/Oxygen/sonic3air
rm -rf "$OUT"
mkdir -p "$STAGE"/{saves,savedata,source/sonic3air/_nativized,___internal,_master_image_template/data} "$OUT/Oxygen/oxygenengine" "$OUT/zip/data"
cp -r "$OXYGEN/oxygenengine/data" "$OUT/Oxygen/oxygenengine/"
cp "$VITA"/shader/*.shader "$OUT/Oxygen/oxygenengine/data/shader/"
cp -r "$OXYGEN"/sonic3air/{data,config.json,oxygenproject.json} "$STAGE/"
ln -s "$OXYGEN/sonic3air/scripts" "$STAGE/scripts"
cp "$ROM" "$STAGE/___internal/Sonic_Knuckles_wSonic3.bin"
cp "$VITA/build-host/s3air_host" "$STAGE/"
cd "$STAGE"
export SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy
echo "Packing data..."
./s3air_host -pack > pack.log 2>&1
echo "Compiling scripts..."
sed -i '0,/{/s//{\n\t"RenderMethod": "software",/' config.json
./s3air_host -nativize > nativize.log 2>&1
cp audiodata.bin audioremaster.bin enginedata.bin gamedata.bin saves/scripts.bin "$OUT/zip/data/"
cp -r "$VITA/shader" "$OUT/zip/data/"
cd "$OUT/zip" && zip -qr ../sonic3air-vita-data.zip data
echo "Created $OUT/sonic3air-vita-data.zip"

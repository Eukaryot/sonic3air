#!/bin/bash
# Takes over the shaders compiled by the Vita into the VPK. Needed after each change in "GxmShaders.h".
#  1. Delete "ux0:data/sonic3air/shadercache" on the Vita, then install and start the game once (this needs "libshacccg.suprx")
#  2. Copy that folder to the PC, and call: update-shaders.sh <copied folder>
#  3. Build again
set -eu
[ $# = 1 ] && ls "$1"/*.gxp >/dev/null || { echo "Usage: $0 <folder with .gxp files>"; exit 1; }
GXP=$(cd "$(dirname "$0")" && pwd)/gxp
mkdir -p "$GXP"; rm -f "$GXP"/*.gxp; cp "$1"/*.gxp "$GXP/"
echo "$(ls "$GXP" | wc -l) shaders"

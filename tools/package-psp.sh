#!/bin/sh
# The PSP package: PSP/GAME/RollingRob/ with EBOOT.PBP, the painted art (art/),
# the rendered art (art-3d/, if there) and the music (music/mp3/), zipped. Unzip it in
# the root of the memory stick (or of PPSSPP's memstick folder).
#   tools/package-psp.sh [build_dir] [out_dir]   default: build-psp out
# The music comes from tools/music_prep.sh (ffmpeg) if music/mp3 is missing.
set -e
B=${1:-build-psp}
OUT=${2:-out}
[ -f "$B/EBOOT.PBP" ] || { echo "no $B/EBOOT.PBP: run tools/build-psp.sh first"; exit 1; }
[ -d music/mp3 ] || tools/music_prep.sh
STAGE="$OUT/psp-stage"
G="$STAGE/PSP/GAME/RollingRob"
rm -rf "$STAGE"
mkdir -p "$G/music"
cp "$B/EBOOT.PBP" "$G/"
cp -R art "$G/"
# the rendered look (and with it the 3D view), where the checkout has it
[ -d art-3d ] && cp -R art-3d "$G/"
cp -R music/mp3 "$G/music/mp3"
# no macOS/Finder leftovers in the package
find "$G" \( -name '.DS_Store' -o -name '._*' -o -name '* 2.*' \) -exec rm -rf {} +
rm -f "$OUT/Rolling-Rob-PSP.zip"
(cd "$STAGE" && zip -qr -X "../Rolling-Rob-PSP.zip" PSP)
rm -rf "$STAGE"
ls -l "$OUT/Rolling-Rob-PSP.zip"

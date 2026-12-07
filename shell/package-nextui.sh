#!/bin/bash
#
# Package the NextUI pak (TrimUI, platform tg5040) from the PortMaster build's binary. Run straight
# after build-portmaster.sh, in the same container:
#
#     docker run --rm -v "$PWD:/src" pockettracker-build \
#         bash -c 'bash /src/shell/build-portmaster.sh && bash /src/shell/package-nextui.sh'
#
# Two zips of the same pak:
#   build/nextui/PocketTracker.pak.zip  the pak folder's CONTENTS at the zip root — the Pak Store's
#                                        format; its name is fixed by pak.json's release_filename
#   build/nextui/nextui-sdcard.zip      Tools/tg5040/PocketTracker.pak/… — unzipped at the card's root
# ⚠️ Nothing is filtered: a step that fails quietly leaves a stale artifact for the next to "verify".
set -euo pipefail

SRC=${SRC:-/src}
BIN=$SRC/build/portmaster/stage/pockettracker/pockettracker.aarch64
OUT=$SRC/build/nextui
PAK=$OUT/stage/PocketTracker.pak

cd "$SRC"
. "$SRC/shell/package-licenses.sh"

if [ ! -x "$BIN" ]; then
    echo "FAIL: $BIN is missing. Run build-portmaster.sh first; it builds and checks the binary."
    exit 1
fi

rm -rf "$OUT"
mkdir -p "$PAK/licenses"
cp "$SRC/shell/nextui/launch.sh"  "$PAK/"
cp "$SRC/shell/nextui/README.md"  "$PAK/"
cp "$SRC/shell/nextui/nextui-config.json" "$PAK/"
cp "$SRC/pak.json"                "$PAK/"
cp "$BIN"                         "$PAK/"
chmod +x "$PAK/launch.sh" "$PAK/pockettracker.aarch64"
copy_licences "$PAK/licenses"

( cd "$PAK" && zip -r "$OUT/PocketTracker.pak.zip" . -x '.*' )
mkdir -p "$OUT/card/Tools/tg5040"
cp -a "$PAK" "$OUT/card/Tools/tg5040/"
( cd "$OUT/card" && zip -r "$OUT/nextui-sdcard.zip" Tools -x '.*' )

echo
echo "############ verify the ZIPS (not the staging folder) ############"
ls -lh "$OUT"/*.zip

# ⚠️ `|| …=0`: grep and unzip exit non-zero on a miss, and pipefail would end the script before the
# FAIL line names it.
check_entry() {   # zip, path inside it, minimum bytes
    local bytes
    bytes=$(unzip -p "$1" "$2" | wc -c) || bytes=0
    echo "  $bytes bytes   $(basename "$1"): $2"
    if [ "$bytes" -lt "$3" ]; then
        echo "FAIL: $2 is missing or too small in $(basename "$1")."
        exit 1
    fi
}
for entry in launch.sh pak.json README.md nextui-config.json pockettracker.aarch64; do
    check_entry "$OUT/PocketTracker.pak.zip" "$entry" 100
    check_entry "$OUT/nextui-sdcard.zip" "Tools/tg5040/PocketTracker.pak/$entry" 100
done
for L in $(licence_names); do
    check_entry "$OUT/PocketTracker.pak.zip" "licenses/$L" 100
done

# The binary in the zip is the one build-portmaster.sh checked (glibc floor, the device's SDL2).
if ! unzip -p "$OUT/PocketTracker.pak.zip" pockettracker.aarch64 | cmp -s - "$BIN"; then
    echo "FAIL: the binary in PocketTracker.pak.zip is not the PortMaster build's."
    exit 1
fi
echo "binary             : identical to the PortMaster build's"

# The release's tag must match this, or the Pak Store refuses the release. The draft job checks it.
echo "pak.json version   : $(sed -n 's/.*"version": *"\([^"]*\)".*/\1/p' "$SRC/pak.json")"

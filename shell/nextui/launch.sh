#!/bin/sh
#
# PocketTracker — NextUI launch script (TrimUI Brick / Brick Pro / Smart Pro, platform tg5040).
#
# NextUI runs this from Tools/<platform>/PocketTracker.pak/ and has already exported PLATFORM,
# SDCARD_PATH, LOGS_PATH and an LD_LIBRARY_PATH that reaches the firmware's own SDL2.
# ⚠️ /bin/sh, not bash.
#
# The built-in pad reaches SDL as an Xbox 360 controller, but its faces are printed the Nintendo way
# round: nextui-config.json seeds ABXY = NINTENDO. Quitting is the app's own: PROJECT -> EXIT.

PAK_DIR=$(cd "$(dirname "$0")" && pwd)
cd "$PAK_DIR" || exit 1

LOG_DIR=${LOGS_PATH:-${SDCARD_PATH:-/mnt/SDCARD}/.userdata/${PLATFORM:-tg5040}/logs}
mkdir -p "$LOG_DIR"
exec > "$LOG_DIR/PocketTracker.txt" 2>&1

echo "PocketTracker launch  $(date)  platform=${PLATFORM:-?} device=${DEVICE:-?}"

# At the card's top level, where a PC sees it first — the same place the Miyoo Mini package uses.
export POCKETTRACKER_HOME="${SDCARD_PATH:-/mnt/SDCARD}/PocketTracker"
mkdir -p "$POCKETTRACKER_HOME"

# ⚠️ Before the first launch: the app seeds its own template when config.json is absent, and that one
# says ABXY AUTO — the button printed A would act as B. A file already there is the user's: left alone.
if [ -f "$POCKETTRACKER_HOME/config.json" ]; then
    echo "config.json      : already present, left alone"
elif cp "$PAK_DIR/nextui-config.json" "$POCKETTRACKER_HOME/config.json"; then
    echo "config.json      : seeded from nextui-config.json (ABXY nintendo)"
else
    echo "config.json      : SEED FAILED - A and B will be swapped until SETTINGS > ABXY is set"
fi

# NextUI puts this on the path already; repeated so the script also runs alone over SSH.
if [ -d /usr/trimui/lib ]; then
    export LD_LIBRARY_PATH="/usr/trimui/lib:${LD_LIBRARY_PATH:-}"
fi

# ── CPU: enough headroom for the audio, given back on exit ───────────────────────────────────────
# The same values the TrimUI PortMaster pak runs ports at. ⚠️ tg5040's steps only: another chip may
# not offer 1.8 GHz, and a refused write would leave its clock wherever the menu had it.
CPU=/sys/devices/system/cpu/cpu0/cpufreq
SAVED_GOV="" SAVED_MIN="" SAVED_MAX=""
if [ "${PLATFORM:-}" = "tg5040" ] && [ -w "$CPU/scaling_governor" ]; then
    SAVED_GOV=$(cat "$CPU/scaling_governor")
    SAVED_MIN=$(cat "$CPU/scaling_min_freq")
    SAVED_MAX=$(cat "$CPU/scaling_max_freq")
    echo ondemand > "$CPU/scaling_governor"
    echo 1800000  > "$CPU/scaling_max_freq"
    echo 1608000  > "$CPU/scaling_min_freq"
    echo "cpu              : ondemand 1.608-1.8 GHz (was $SAVED_GOV $SAVED_MIN-$SAVED_MAX)"
fi

# An unzip on a PC can drop the binary's +x. Harmless on a FAT card, which has no permission bits.
chmod +x "$PAK_DIR/pockettracker.aarch64" 2>/dev/null || true

"$PAK_DIR/pockettracker.aarch64"
echo "exit status      : $?"

# ⚠️ Minimum first: a maximum below the current minimum is refused.
if [ -n "$SAVED_GOV" ]; then
    echo "$SAVED_MIN" > "$CPU/scaling_min_freq"
    echo "$SAVED_MAX" > "$CPU/scaling_max_freq"
    echo "$SAVED_GOV" > "$CPU/scaling_governor"
fi

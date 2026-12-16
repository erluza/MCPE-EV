#!/bin/sh
set -eu

ELF=${1:-/home/user/Minecraft-PE-Erluzas-Version/bin/ps2/mcpe.elf}
OUT=${2:-/home/user/Minecraft-PE-Erluzas-Version/build/smoke_world.png}
DISP=${MCPE_SMOKE_DISP:-:99}
BASE=${MCPE_PCSX2_BASE:-/tmp/mcpe-pcsx2-smoke}
BIN=${PCSX2_BIN:-pcsx2-qt}

find "$HOME/.config/PCSX2/bios" -maxdepth 1 -type f -iname '*.bin' \
  | grep -q . || { echo "no PS2 BIOS found in ~/.config/PCSX2/bios" >&2; exit 2; }

mkdir -p "$(dirname "$OUT")"
rm -rf "$BASE"
mkdir -p "$BASE/PCSX2/inis"
for d in bios inis memcards sstates snaps cheats patches resources textures; do
  [ -d "$HOME/.config/PCSX2/$d" ] && cp -a "$HOME/.config/PCSX2/$d" "$BASE/PCSX2/"
done

python3 - "$BASE/PCSX2/inis/PCSX2.ini" <<'PY'
import re, sys
p = sys.argv[1]
s = open(p).read()
for k, v in [
    ('SetupWizardIncomplete', 'false'),
    ('HostFs', 'true'),
    ('Renderer', '12'),
    ('EnableEEConsole', 'true'),
    ('EnableIOPConsole', 'true'),
    ('Cross', 'Keyboard/K'),
    ('Circle', 'Keyboard/L'),
    ('Up', 'Keyboard/W'),
    ('Down', 'Keyboard/S'),
    ('Left', 'Keyboard/A'),
    ('Right', 'Keyboard/D'),
]:
    if re.search(r'(?m)^%s\s*=' % k, s):
        s = re.sub(r'(?m)^%s\s*=.*$' % k, '%s = %s' % (k, v), s)
open(p, 'w').write(s)
PY

XVFB_OWNED=0
if ! pgrep -x Xvfb >/dev/null 2>&1; then
  Xvfb "$DISP" -screen 0 1280x800x24 -ac +extension GLX +render -noreset >/dev/null 2>&1 &
  XVFB_PID=$!
  XVFB_OWNED=1
  sleep 1
fi

PCSX2_PID=""
cleanup() {
  if [ -n "$PCSX2_PID" ]; then
    kill "$PCSX2_PID" 2>/dev/null || true
    sleep 1
    kill -9 "$PCSX2_PID" 2>/dev/null || true
  fi
  if [ "$XVFB_OWNED" -eq 1 ]; then
    kill "$XVFB_PID" 2>/dev/null || true
  fi
}
trap cleanup EXIT

rm -f "$BASE/PCSX2/snaps/"*.png
cd "$(dirname "$ELF")"
env -u WAYLAND_DISPLAY DISPLAY="$DISP" QT_QPA_PLATFORM=xcb \
  LIBGL_ALWAYS_SOFTWARE=1 XDG_CONFIG_HOME="$BASE" \
  "$BIN" -nofullscreen -fastboot "$ELF" >"$BASE/pcsx2.log" 2>&1 &
PCSX2_PID=$!

sleep 14

WID=$(DISPLAY="$DISP" xdotool search --onlyvisible --class "pcsx2" 2>/dev/null | head -n 1 || true)
if [ -n "$WID" ]; then
  DISPLAY="$DISP" xdotool windowactivate --sync "$WID" 2>/dev/null || true
fi

send_key() {
  DISPLAY="$DISP" xdotool keydown "$1" || true
  sleep 0.2
  DISPLAY="$DISP" xdotool keyup "$1" || true
}

# Play -> Select/Create World -> Confirm -> Wait world gen
send_key k
sleep 3
send_key k
sleep 3
send_key k
sleep 35

DISPLAY="$DISP" xdotool key F8 || true
sleep 2

SNAP=$(find "$BASE/PCSX2/snaps" -name '*.png' | head -n 1 || true)
echo "PCSX2_LOG=$BASE/pcsx2.log"
if [ -n "$SNAP" ]; then
  cp "$SNAP" "$OUT"
  echo "SNAP_OK=$OUT"
else
  ffmpeg -y -loglevel error -f x11grab -video_size 1280x800 -i "$DISP" -vframes 1 "$OUT" 2>/dev/null || true
  if [ -s "$OUT" ]; then
    echo "X11_SNAP_OK=$OUT"
  else
    echo "NO_SNAP_FOUND"
    exit 1
  fi
fi

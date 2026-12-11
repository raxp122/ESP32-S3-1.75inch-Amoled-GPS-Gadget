#!/bin/sh
# Screen simulator: builds LVGL and the real AmuletOS screens for the PC (gcc, fake hardware
# in stubs.c), runs the scenes of sim_main.c and writes tools/sim/out/*.png plus
# out/layout-report.md (text outside the circle). Needs one `idf.py build` first (for
# build/config/sdkconfig.h), tools/fetch_deps.sh and Python with Pillow.
set -e
cd "$(dirname "$0")"
R=../..
M=$R/main
LV=$R/components/lvgl
CFLAGS="-w -O1 -I$LV -I$LV/src -Iinc -DLV_CONF_KCONFIG_EXTERNAL_INCLUDE=\"sdkconfig_host.h\""
mkdir -p obj out
if [ ! -f obj/liblvgl.a ]; then
    for f in $(find $LV/src -name '*.c'); do
        o=obj/$(echo "$f" | sed "s|$LV/src/||; s|/|_|g; s|\.c$|.o|")
        gcc $CFLAGS -c "$f" -o "$o" &
    done
    wait
    ar rcs obj/liblvgl.a obj/*.o
fi
APPS="dice home gallery upload clock info quick settings_app keyboard wifi ota_app calendar battery_off tarot trail_app timer morse"
SRC="$M/ui.c $M/menu.c $M/i18n.c $M/core.c $M/power.c $M/trail.c $M/timers.c $M/fonts/*.c"
for a in $APPS; do SRC="$SRC $M/apps/$a.c"; done
# the tarot pack, drawn once, with its JPEGs turned into raw RGB565 for the stubs
if [ ! -f obj/packs/tarot/cards.txt ]; then
    python3 ../packs/tarot.py obj/packs/tarot > /dev/null
    python3 - <<'PY'
from PIL import Image
import glob, struct
for f in glob.glob('obj/packs/tarot/**/*.jpg', recursive=True):
    im = Image.open(f).convert('RGB')
    w, h = im.size
    px = bytearray(b'RAW5' + struct.pack('<HH', w, h))
    for r, g, b in im.getdata():
        v = (r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)
        px += struct.pack('<H', v)
    open(f, 'wb').write(px)
PY
fi
# a walked trail that ends where the simulated GPS is (Milan), and a saved place
rm -rf obj/trail && mkdir -p obj/trail
python3 - <<'PY'
import math
pts = []
lat, lon = 45.4602, 9.1838
for i in range(40):   # a winding walk north-east, a point every 30 s
    pts.append((lat, lon, 1764500000 + i * 30))
    a = math.radians(40 + 35 * math.sin(i / 4))
    lat += 0.000105 * math.cos(a); lon += 0.000148 * math.sin(a)
end = pts[-1]
dl, dn = 45.4642 - end[0], 9.19 - end[1]
pts = [(la + dl * i / 39, lo + dn * i / 39, t) for i, (la, lo, t) in enumerate(pts)]
open('obj/trail/track.txt', 'w').write(''.join('%.6f,%.6f,%d\n' % p for p in pts))
open('obj/trail/places.txt', 'w').write('45.466100,9.195200,1764496800,Parcheggio\n')
PY
gcc $CFLAGS -I$M -I$M/apps -DTRAIL_DIR=\"obj/trail\" $SRC stubs.c sim_main.c obj/liblvgl.a -lm -o obj/sim &
# the dice firmware (only the dice): its scenes are D*.png, its report layout-report-dice.md
gcc $CFLAGS -DAMULET_DICE=1 -I$M -I$M/apps -DTRAIL_DIR=\"obj/trail\" $SRC stubs.c sim_main.c obj/liblvgl.a -lm -o obj/sim-dice &
wait
rm -f out/*.ppm out/*.png
./obj/sim
./obj/sim-dice
python3 - <<'PY'
from PIL import Image, ImageDraw
import glob, os
for f in sorted(glob.glob('out/*.ppm')):
    im = Image.open(f).convert('RGB')
    mask = Image.new('L', im.size, 0)
    ImageDraw.Draw(mask).ellipse((0, 0, im.size[0] - 1, im.size[1] - 1), fill=255)
    bg = Image.new('RGB', im.size, (52, 52, 56))   # outside the circle there is no screen
    bg.paste(im, (0, 0), mask)
    ImageDraw.Draw(bg).ellipse((0, 0, im.size[0] - 1, im.size[1] - 1), outline=(96, 96, 104), width=2)
    bg.save(f[:-4] + '.png')
    os.remove(f)
PY
echo "screenshots in tools/sim/out"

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
APPS="dice home gallery upload clock info quick settings_app keyboard wifi ota_app calendar battery_off tarot map"
SRC="$M/ui.c $M/menu.c $M/i18n.c $M/core.c $M/power.c $M/fonts/*.c"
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
# map tiles of a made-up town for the Map scenes, raw like the cards
if [ ! -f obj/maps/amulet/maps/info.txt ]; then
    python3 sample_map.py obj/sample_osm.json
    python3 ../maps/make_map.py --center 45.4642,9.19 --radius 1.2 --zooms 13-16 --osm obj/sample_osm.json --out obj/maps > /dev/null
    python3 - <<'PY'
from PIL import Image
import glob, struct
for f in glob.glob('obj/maps/**/*.jpg', recursive=True):
    im = Image.open(f).convert('RGB')
    w, h = im.size
    px = bytearray(b'RAW5' + struct.pack('<HH', w, h))
    for r, g, b in im.getdata():
        px += struct.pack('<H', (r >> 3) << 11 | (g >> 2) << 5 | (b >> 3))
    open(f, 'wb').write(px)
PY
fi
gcc $CFLAGS -I$M -I$M/apps -DMAPS_DIR=\"obj/maps/amulet/maps\" $SRC stubs.c sim_main.c obj/liblvgl.a -lm -o obj/sim
rm -f out/*.ppm out/*.png
./obj/sim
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

#!/usr/bin/env python3
"""Builds one map of regions.txt: download from Geofabrik, convert with make_vector.py. Writes
OUT/<file>.amv and OUT/<file>.line (its catalog line, format in main/core.h).

    python3 tools/maps/build_area.py "Europe|Italy|Centro|europe/italy/centro" OUT_DIR
    python3 tools/maps/build_area.py --list tools/maps/regions.txt      (the areas, as JSON)
"""
import json, os, sys, time, urllib.request
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

GEOFABRIK = "https://download.geofabrik.de/%s-latest.osm.pbf"


def rows(path):
    return [r.strip() for r in open(path, encoding="utf-8") if r.strip() and not r.startswith("#")]


def main():
    if sys.argv[1] == "--list":
        print(json.dumps(rows(sys.argv[2])))
        return
    import make_vector
    row, out = sys.argv[1], sys.argv[2]
    os.makedirs(out, exist_ok=True)
    continent, country, area, path = row.split("|")
    name = path.replace("/", "-") + ".amv"
    pbf = os.path.join(out, "input.osm.pbf")
    req = urllib.request.Request(GEOFABRIK % path, headers={"User-Agent": "AmuletOS-maps/1"})
    for attempt in range(6):   # the runner's network is sometimes not ready yet
        try:
            with urllib.request.urlopen(req, timeout=900) as r, open(pbf, "wb") as f:
                while True:
                    b = r.read(1 << 20)
                    if not b: break
                    f.write(b)
            break
        except OSError as e:
            if attempt == 5: raise
            print("download failed (%s), again in %d s" % (e, 20 * (attempt + 1)), flush=True)
            time.sleep(20 * (attempt + 1))
    print("%s: %.0f MB of OpenStreetMap data" % (path, os.path.getsize(pbf) / 1e6), flush=True)
    t0, date = time.time(), int(time.strftime("%Y%m%d"))
    tiles = make_vector.Tiles()
    make_vector.Reader(tiles, False).apply_file(pbf, locations=True, idx="flex_mem")
    n, size = make_vector.write(tiles, os.path.join(out, name), date)
    os.remove(pbf)
    print("%s: %d tiles, %.1f MB, %.0f s" % (name, n, size / 1e6, time.time() - t0))
    with open(os.path.join(out, name + ".line"), "w", encoding="utf-8") as f:
        f.write("|".join((continent, country, area, name, str(size), str(date))) + "\n")


if __name__ == "__main__":
    main()

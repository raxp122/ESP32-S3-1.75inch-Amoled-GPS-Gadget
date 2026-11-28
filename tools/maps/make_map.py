#!/usr/bin/env python3
"""Offline map tiles for the Map app, in the pendant's dark neon style, from OpenStreetMap data.

    python3 tools/maps/make_map.py --center 45.4642,9.19 --radius 5 --out /Volumes/SDCARD
    python3 tools/maps/make_map.py --bbox 45.43,9.14,45.50,9.24 --zooms 12-16 --out ./sd

Writes <out>/amulet/maps/<z>/<x>/<y>.jpg (256 px JPEG, Web Mercator like OpenStreetMap) and
<out>/amulet/maps/info.txt: copy the "amulet" folder onto the microSD (or point --out at the
card). Runs on your computer: the data comes from the Overpass API (one query, saved next to the
tiles as osm.json so the tiles can be drawn again with --osm). Needs Pillow.

Size, roughly: a 5 km radius at zoom 12-16 is about 400 tiles, 5-10 MB; a 20 km radius up to
zoom 15 about 2000 tiles, 20-40 MB. Buildings are drawn only at zoom 16 and up, and only asked
for when the area is small (radius up to 4 km), to keep the query reasonable.

Map data (c) OpenStreetMap contributors, ODbL: the app shows the credit on the map.
"""
import argparse, json, math, os, sys, time, urllib.parse, urllib.request
from PIL import Image, ImageChops, ImageDraw, ImageFilter

TILE = 256
SS = 2                    # supersampling
PAD = 32                  # drawn around each tile so lines crossing the edge join up

BG = (6, 6, 12)
GREEN = (10, 34, 22); WATER = (8, 26, 56); WATER_EDGE = (40, 120, 210)
BUILDING = (24, 24, 36); BUILDING_EDGE = (50, 50, 72)
ROADS = [   # (highway values, colour, width at zoom 15 in px, glow)
    (("motorway", "trunk", "motorway_link", "trunk_link"), (255, 70, 200), 5.0, True),
    (("primary", "primary_link"), (255, 200, 80), 4.0, True),
    (("secondary", "secondary_link"), (150, 110, 255), 3.5, True),
    (("tertiary", "tertiary_link"), (60, 200, 240), 3.0, True),
    (("residential", "unclassified", "living_street", "road"), (60, 150, 180), 2.2, False),
    (("service", "pedestrian", "track"), (70, 90, 110), 1.4, False),
    (("footway", "path", "cycleway", "steps", "bridleway"), (90, 90, 120), 1.0, False),
]
RAIL = (120, 120, 140)


def project(lat, lon, z):
    lat = max(-85.05112878, min(85.05112878, lat))
    n = TILE * 2 ** z
    s = math.sin(math.radians(lat))
    return (lon + 180) / 360 * n, (0.5 - math.log((1 + s) / (1 - s)) / (4 * math.pi)) * n


def tile_range(bbox, z):
    s, w, n, e = bbox
    x0, y0 = project(n, w, z); x1, y1 = project(s, e, z)
    return int(x0 // TILE), int(y0 // TILE), int(x1 // TILE), int(y1 // TILE)


def fetch(bbox, buildings, url):
    b = "%f,%f,%f,%f" % bbox
    parts = ['way["highway"](%s);' % b, 'way["railway"="rail"](%s);' % b, 'way["waterway"~"river|stream|canal"](%s);' % b,
             'way["natural"~"water|wood|scrub|heath|grassland"](%s);' % b, 'relation["natural"~"water|wood"](%s);' % b,
             'way["landuse"~"forest|grass|meadow|park|cemetery|recreation_ground|village_green|orchard|vineyard"](%s);' % b,
             'way["leisure"~"park|garden|pitch|nature_reserve"](%s);' % b, 'way["water"](%s);' % b]
    if buildings: parts.append('way["building"](%s);' % b)
    q = "[out:json][timeout:300];(%s);out geom;" % "".join(parts)
    req = urllib.request.Request(url, data=urllib.parse.urlencode({"data": q}).encode(),
                                 headers={"User-Agent": "AmuletOS-map-tool/1"})
    print("asking Overpass for the map data (can take a minute)...")
    with urllib.request.urlopen(req, timeout=360) as r:
        return json.load(r)


def classify(tags):
    if "building" in tags: return "building"
    if tags.get("natural") == "water" or "water" in tags or tags.get("waterway") == "riverbank": return "water"
    if tags.get("waterway") in ("river", "stream", "canal"): return "river"
    if tags.get("natural") in ("wood", "scrub", "heath", "grassland") or tags.get("landuse") or tags.get("leisure"): return "green"
    if tags.get("railway") == "rail": return "rail"
    if "highway" in tags:
        for i, (vals, *_rest) in enumerate(ROADS):
            if tags["highway"] in vals: return "road%d" % i
    return None


def features(osm):
    out = []
    for el in osm.get("elements", []):
        kind = classify(el.get("tags", {}))
        if not kind: continue
        rings = []
        if el["type"] == "way" and "geometry" in el:
            rings.append([(p["lat"], p["lon"]) for p in el["geometry"]])
        elif el["type"] == "relation":
            for m in el.get("members", []):
                if m.get("role") == "outer" and "geometry" in m:
                    rings.append([(p["lat"], p["lon"]) for p in m["geometry"]])
        for r in rings:
            if len(r) < 2: continue
            lats = [p[0] for p in r]; lons = [p[1] for p in r]
            out.append((kind, r, (min(lats), min(lons), max(lats), max(lons))))
    return out


def render_tile(feats, z, tx, ty):
    size = (TILE + 2 * PAD) * SS
    ox, oy = tx * TILE - PAD, ty * TILE - PAD
    scale = 2 ** (z - 15)

    def px(r): return [((project(la, lo, z)[0] - ox) * SS, (project(la, lo, z)[1] - oy) * SS) for la, lo in r]

    base = Image.new("RGB", (size, size), BG); bd = ImageDraw.Draw(base)
    glow = Image.new("RGB", (size, size)); gd = ImageDraw.Draw(glow)
    order = ["green", "water", "river", "building", "rail"] + ["road%d" % i for i in range(len(ROADS) - 1, -1, -1)]
    by_kind = {}
    for f in feats: by_kind.setdefault(f[0], []).append(f[1])
    for kind in order:
        for ring in by_kind.get(kind, []):
            pts = px(ring)
            if kind == "green" and len(pts) > 2: bd.polygon(pts, fill=GREEN)
            elif kind == "water" and len(pts) > 2:
                bd.polygon(pts, fill=WATER); bd.line(pts + [pts[0]], fill=WATER_EDGE, width=max(1, int(1.2 * SS)))
            elif kind == "river":
                bd.line(pts, fill=WATER_EDGE, width=max(1, int(2.5 * scale * SS)), joint="curve")
            elif kind == "building" and len(pts) > 2 and z >= 16:
                bd.polygon(pts, fill=BUILDING, outline=BUILDING_EDGE)
            elif kind == "rail":
                bd.line(pts, fill=RAIL, width=max(1, int(1.5 * scale * SS)))
            elif kind.startswith("road"):
                _, col, w, has_glow = ROADS[int(kind[4:])]
                if z < 14 and int(kind[4:]) >= 5: continue      # small paths only when zoomed in
                if z < 13 and int(kind[4:]) >= 4: continue
                width = max(1, int(w * scale * SS))
                (gd if has_glow else bd).line(pts, fill=col, width=width, joint="curve")
    im = ImageChops.add(base, glow.filter(ImageFilter.GaussianBlur(3 * SS)))
    im = ImageChops.add(im, glow)
    im = im.resize((TILE + 2 * PAD, TILE + 2 * PAD), Image.LANCZOS)
    return im.crop((PAD, PAD, PAD + TILE, PAD + TILE))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--center", help="lat,lon")
    ap.add_argument("--radius", type=float, default=5, help="km around the centre (default 5)")
    ap.add_argument("--bbox", help="south,west,north,east")
    ap.add_argument("--zooms", default="12-16", help="first-last zoom (default 12-16)")
    ap.add_argument("--out", required=True, help="folder that becomes the root of the microSD")
    ap.add_argument("--osm", help="Overpass JSON already downloaded (skips the download)")
    ap.add_argument("--overpass", default="https://overpass-api.de/api/interpreter")
    ap.add_argument("--quality", type=int, default=80)
    a = ap.parse_args()
    if a.bbox:
        bbox = tuple(float(v) for v in a.bbox.split(","))
        radius = max(abs(bbox[2] - bbox[0]) * 111, abs(bbox[3] - bbox[1]) * 111 * math.cos(math.radians(bbox[0]))) / 2
    elif a.center:
        lat, lon = (float(v) for v in a.center.split(","))
        dlat = a.radius / 111.0; dlon = a.radius / (111.0 * math.cos(math.radians(lat)))
        bbox = (lat - dlat, lon - dlon, lat + dlat, lon + dlon); radius = a.radius
    else:
        sys.exit("give --center lat,lon (with --radius) or --bbox s,w,n,e")
    z0, z1 = (int(v) for v in a.zooms.split("-"))
    maps = os.path.join(a.out, "amulet", "maps")
    os.makedirs(maps, exist_ok=True)
    if a.osm:
        osm = json.load(open(a.osm, encoding="utf-8"))
    else:
        osm = fetch(bbox, radius <= 4, a.overpass)
        json.dump(osm, open(os.path.join(maps, "osm.json"), "w"))
    feats = features(osm)
    print("%d map features" % len(feats))
    total, size, t0 = 0, 0, time.time()
    for z in range(z0, z1 + 1):
        x0, y0, x1, y1 = tile_range(bbox, z)
        # tiles of this zoom: the features that touch them (with a margin for wide lines)
        for tx in range(x0, x1 + 1):
            for ty in range(y0, y1 + 1):
                m = 2 ** (z - 15) * 0.002 + 0.0005
                n_lat = math.degrees(math.atan(math.sinh(math.pi * (1 - 2 * ty / 2 ** z))))
                s_lat = math.degrees(math.atan(math.sinh(math.pi * (1 - 2 * (ty + 1) / 2 ** z))))
                w_lon = tx / 2 ** z * 360 - 180; e_lon = (tx + 1) / 2 ** z * 360 - 180
                near = [f for f in feats if f[2][0] <= n_lat + m and f[2][2] >= s_lat - m and f[2][1] <= e_lon + m and f[2][3] >= w_lon - m]
                d = os.path.join(maps, str(z), str(tx))
                os.makedirs(d, exist_ok=True)
                p = os.path.join(d, "%d.jpg" % ty)
                render_tile(near, z, tx, ty).save(p, quality=a.quality)
                total += 1; size += os.path.getsize(p)
        print("zoom %d: done (%d tiles so far, %.1f MB)" % (z, total, size / 1e6))
    with open(os.path.join(maps, "info.txt"), "w") as f:
        f.write("minzoom=%d\nmaxzoom=%d\nbbox=%f,%f,%f,%f\n" % (z0, z1, *bbox))
        f.write("attribution=(c) OpenStreetMap contributors, ODbL\n")
    print("%d tiles, %.1f MB in %s (%.0f s). Copy the 'amulet' folder onto the microSD." % (total, size / 1e6, maps, time.time() - t0))


if __name__ == "__main__":
    main()

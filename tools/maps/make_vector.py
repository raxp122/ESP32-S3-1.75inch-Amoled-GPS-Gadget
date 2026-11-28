#!/usr/bin/env python3
"""OpenStreetMap data (.osm.pbf from Geofabrik, or .osm XML) -> AmuletOS vector map (.amv).

    python3 tools/maps/make_vector.py italy-centro-latest.osm.pbf italia-centro.amv

The format is described in main/core.h (AMV1). Three levels of detail: tiles of zoom 8 (main
roads, big water), 11 (down to tertiary roads) and 14 (everything, with street names). Lines
and areas are clipped to each tile (a little margin so wide lines join up), simplified for the
level and stored as delta-coded points in 1/4096 of the tile.

Needs: pip install osmium shapely. Map data (c) OpenStreetMap contributors, ODbL.
"""
import argparse, math, struct, sys, time
import osmium
from shapely.geometry import LineString, Polygon, box
from shapely.validation import make_valid

UNITS = 4096
MARGIN = 64                      # units outside the tile kept when clipping
MAX_POINTS = 1000                # longer lines are split

MOTORWAY, PRIMARY, SECONDARY, TERTIARY, STREET, SERVICE, PATH, RAIL, RIVER, STREAM, WATER, GREEN, BUILDING = range(13)
HIGHWAY = {
    "motorway": MOTORWAY, "motorway_link": MOTORWAY, "trunk": MOTORWAY, "trunk_link": MOTORWAY,
    "primary": PRIMARY, "primary_link": PRIMARY, "secondary": SECONDARY, "secondary_link": SECONDARY,
    "tertiary": TERTIARY, "tertiary_link": TERTIARY,
    "residential": STREET, "unclassified": STREET, "living_street": STREET, "road": STREET,
    "service": SERVICE, "pedestrian": SERVICE, "track": SERVICE,
    "footway": PATH, "path": PATH, "cycleway": PATH, "steps": PATH, "bridleway": PATH,
}
GREEN_TAGS = {("natural", v) for v in ("wood", "scrub", "heath", "grassland")} | \
             {("landuse", v) for v in ("forest", "grass", "meadow", "park", "recreation_ground", "village_green",
                                       "orchard", "vineyard", "cemetery")} | \
             {("leisure", v) for v in ("park", "garden", "nature_reserve")}

# (level, kinds kept, kinds named, simplify tolerance in units, smallest area in units^2)
LEVELS = [
    (8, {MOTORWAY, PRIMARY, RIVER, WATER}, set(), 10, 40 * 40),
    (11, {MOTORWAY, PRIMARY, SECONDARY, TERTIARY, RAIL, RIVER, WATER, GREEN}, {MOTORWAY, PRIMARY, SECONDARY}, 8, 24 * 24),
    (14, set(range(13)), {MOTORWAY, PRIMARY, SECONDARY, TERTIARY, STREET, RIVER}, 3, 0),
]


def tile_xy(lon, lat, z):
    """fractional tile coordinates at zoom z"""
    lat = max(-85.05112878, min(85.05112878, lat))
    n = 2 ** z
    s = math.sin(math.radians(lat))
    return (lon + 180) / 360 * n, (0.5 - math.log((1 + s) / (1 - s)) / (4 * math.pi)) * n


def varint(v, out):
    while True:
        b = v & 0x7F
        v >>= 7
        out.append(b | (0x80 if v else 0))
        if not v: return


def zig(v): return (v << 1) ^ (v >> 31) if v >= 0 else ((-v) << 1) - 1


class Tiles:
    def __init__(self):
        self.tiles = {}            # (level, x, y) -> [names list, name index dict, features bytearray, count]
        self.bbox = [90, 180, -90, -180]

    def add(self, level, tx, ty, kind, name, area, pts):
        t = self.tiles.get((level, tx, ty))
        if t is None:
            t = self.tiles[(level, tx, ty)] = [[], {}, bytearray(), 0]
        out = t[2]
        out.append(kind)
        out.append((1 if name else 0) | (2 if area else 0))
        if name:
            i = t[1].get(name)
            if i is None:
                i = t[1][name] = len(t[0])
                t[0].append(name)
            varint(i, out)
        varint(len(pts), out)
        px = py = 0
        for x, y in pts:
            varint(zig(x - px), out); varint(zig(y - py), out)
            px, py = x, y
        t[3] += 1

    def blob(self, key):
        names, _, feats, count = self.tiles[key]
        out = bytearray()
        varint(len(names), out)
        for n in names:
            b = n.encode("utf-8")[:120]
            varint(len(b), out); out += b
        varint(count, out)
        return bytes(out + feats)


def emit(tiles, kind, name, coords, area):
    """clip a line or an area (lon/lat coords) into the tiles of every level that keeps it"""
    for level, kinds, named, tol, min_area in LEVELS:
        if kind not in kinds: continue
        pts = [tile_xy(lo, la, level) for lo, la in coords]
        xs = [p[0] for p in pts]; ys = [p[1] for p in pts]
        m = MARGIN / UNITS
        for tx in range(int(math.floor(min(xs) - m)), int(math.floor(max(xs) + m)) + 1):
            for ty in range(int(math.floor(min(ys) - m)), int(math.floor(max(ys) + m)) + 1):
                local = [((x - tx) * UNITS, (y - ty) * UNITS) for x, y in pts]
                clip = box(-MARGIN, -MARGIN, UNITS + MARGIN, UNITS + MARGIN)
                try:
                    g = Polygon(local) if area else LineString(local)
                    if area and not g.is_valid: g = make_valid(g)
                    inside = all(-MARGIN <= x <= UNITS + MARGIN and -MARGIN <= y <= UNITS + MARGIN for x, y in local)
                    if not inside: g = g.intersection(clip)
                    g = g.simplify(tol)
                except Exception:
                    continue
                for part in parts(g, area):
                    if area and part.area < min_area: continue
                    ring = list(part.exterior.coords)[:-1] if area else list(part.coords)
                    q = [(int(round(x)), int(round(y))) for x, y in ring]
                    q = [p for i, p in enumerate(q) if i == 0 or p != q[i - 1]]
                    if len(q) < (3 if area else 2): continue
                    for i in range(0, len(q), MAX_POINTS - 1):
                        chunk = q[i:i + MAX_POINTS]
                        if len(chunk) >= 2: tiles.add(level, tx, ty, kind, name if kind in named else None, area, chunk)


def parts(g, area):
    if g.is_empty: return []
    t = g.geom_type
    if area and t == "Polygon": return [g]
    if not area and t == "LineString": return [g]
    if t in ("MultiPolygon", "MultiLineString", "GeometryCollection"):
        return [p for p in g.geoms if (p.geom_type == "Polygon") == area and p.geom_type in ("Polygon", "LineString")]
    return []


class Reader(osmium.SimpleHandler):
    def __init__(self, tiles, buildings):
        super().__init__()
        self.t, self.buildings, self.n = tiles, buildings, 0

    def note(self, coords):
        b = self.t.bbox
        for lo, la in coords:
            if la < b[0]: b[0] = la
            if lo < b[1]: b[1] = lo
            if la > b[2]: b[2] = la
            if lo > b[3]: b[3] = lo

    def way(self, w):
        tags = w.tags
        kind = None
        if "highway" in tags: kind = HIGHWAY.get(tags["highway"])
        elif tags.get("railway") == "rail": kind = RAIL
        elif tags.get("waterway") in ("river", "canal"): kind = RIVER
        elif tags.get("waterway") == "stream": kind = STREAM
        if kind is None: return
        try:
            coords = [(n.lon, n.lat) for n in w.nodes]
        except osmium.InvalidLocationError:
            return
        if len(coords) < 2: return
        self.note(coords)
        emit(self.t, kind, tags.get("name"), coords, False)
        self.count()

    def area(self, a):
        tags = a.tags
        kind = None
        if tags.get("natural") == "water" or "water" in tags or tags.get("landuse") in ("reservoir", "basin"): kind = WATER
        elif any((k, tags.get(k)) in GREEN_TAGS for k in ("natural", "landuse", "leisure")): kind = GREEN
        elif self.buildings and "building" in tags: kind = BUILDING
        if kind is None: return
        try:
            for outer in a.outer_rings():
                coords = [(n.lon, n.lat) for n in outer]
                if len(coords) >= 4:
                    self.note(coords)
                    emit(self.t, kind, None, coords, True)
        except osmium.InvalidLocationError:
            return
        self.count()

    def count(self):
        self.n += 1
        if self.n % 50000 == 0: print("  %d features..." % self.n, flush=True)


def write(tiles, path, date):
    keys = sorted(tiles.tiles)
    blobs = [tiles.blob(k) for k in keys]
    head = 32 + 20 * len(keys)
    out = open(path, "wb")
    b = tiles.bbox
    out.write(b"AMV1" + struct.pack("<I4iII", len(keys), int(b[0] * 1e6), int(b[1] * 1e6), int(b[2] * 1e6), int(b[3] * 1e6), date, 0))
    off = head
    for (level, x, y), blob in zip(keys, blobs):
        out.write(struct.pack("<BBHIIII", level, 0, 0, x, y, off, len(blob)))
        off += len(blob)
    for blob in blobs: out.write(blob)
    out.close()
    return len(keys), off


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("input", help=".osm.pbf (Geofabrik) or .osm")
    ap.add_argument("output", help=".amv")
    ap.add_argument("--date", type=int, default=int(time.strftime("%Y%m%d")))
    ap.add_argument("--buildings", action="store_true", help="also the buildings (much bigger)")
    a = ap.parse_args()
    t0 = time.time()
    tiles = Tiles()
    Reader(tiles, a.buildings).apply_file(a.input, locations=True, idx="flex_mem")
    n, size = write(tiles, a.output, a.date)
    print("%s: %d tiles, %.1f MB, %.0f s" % (a.output, n, size / 1e6, time.time() - t0))


if __name__ == "__main__":
    main()

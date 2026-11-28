# A made-up town (streets, a river, a park with a lake, buildings) in the Overpass JSON format,
# for the simulator's Map scenes: python3 sample_map.py OUT.json
import json, math, random, sys
random.seed(1)
lat0, lon0 = 45.4642, 9.19
els = []; i = 0
def way(tags, pts):
    global i; i += 1
    els.append({"type": "way", "id": i, "tags": tags, "geometry": [{"lat": a, "lon": b} for a, b in pts]})
dl = 0.0009; dn = 0.0013
for k in range(-12, 13):
    h = "primary" if k == 0 else "secondary" if k % 6 == 0 else "tertiary" if k % 3 == 0 else "residential"
    way({"highway": h}, [(lat0 + k * dl + 0.0002 * math.sin(t / 3), lon0 + (t - 20) * dn) for t in range(41)])
    way({"highway": h}, [(lat0 + (t - 20) * dl, lon0 + k * dn + 0.0003 * math.sin(t / 4)) for t in range(41)])
way({"highway": "motorway"}, [(lat0 - 0.012 + t * 0.0012, lon0 - 0.02 + t * 0.002) for t in range(21)])
way({"waterway": "river"}, [(lat0 + 0.004 * math.sin(t / 5) - 0.006, lon0 - 0.02 + t * 0.001) for t in range(41)])
way({"leisure": "park"}, [(lat0 + 0.002 + 0.003 * math.sin(a), lon0 + 0.004 + 0.004 * math.cos(a)) for a in [k / 20 * 2 * math.pi for k in range(21)]])
way({"natural": "water"}, [(lat0 + 0.0025 + 0.0008 * math.sin(a), lon0 + 0.004 + 0.0012 * math.cos(a)) for a in [k / 16 * 2 * math.pi for k in range(17)]])
for k in range(300):
    a = lat0 + random.uniform(-0.008, 0.008); b = lon0 + random.uniform(-0.012, 0.012)
    s = 0.00012
    way({"building": "yes"}, [(a, b), (a + s, b), (a + s, b + s * 1.5), (a, b + s * 1.5), (a, b)])
for k in range(40):
    a = lat0 + random.uniform(-0.008, 0.008); b = lon0 + random.uniform(-0.012, 0.012)
    way({"highway": "footway"}, [(a, b), (a + 0.0006, b + 0.0009)])
json.dump({"elements": els}, open(sys.argv[1], "w"))

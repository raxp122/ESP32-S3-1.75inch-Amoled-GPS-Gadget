# A made-up town (streets with names, a motorway, a river, a park with a lake, buildings) as an
# OpenStreetMap XML file, for the simulator's Map scenes and for testing tools/maps:
#   python3 sample_map.py OUT.osm
import math, random, sys
from xml.sax.saxutils import quoteattr

random.seed(1)
lat0, lon0 = 45.4642, 9.19
nodes, ways = [], []


def node(lat, lon):
    nodes.append((len(nodes) + 1, lat, lon))
    return len(nodes)


def way(tags, pts, closed=False):
    ids = [node(a, b) for a, b in pts]
    if closed: ids.append(ids[0])
    ways.append((len(ways) + 1, ids, tags))


dl, dn = 0.0009, 0.0013
names = ["Via Roma", "Via Dante", "Corso Italia", "Via Verdi", "Viale Europa", "Via Mazzini", "Via Garibaldi", "Via Manzoni"]
for k in range(-12, 13):
    h = "primary" if k == 0 else "secondary" if k % 6 == 0 else "tertiary" if k % 3 == 0 else "residential"
    way({"highway": h, "name": names[(k + 12) % len(names)]}, [(lat0 + k * dl + 0.0002 * math.sin(t / 3), lon0 + (t - 20) * dn) for t in range(41)])
    way({"highway": h, "name": names[(k + 15) % len(names)] + " Nord"}, [(lat0 + (t - 20) * dl, lon0 + k * dn + 0.0003 * math.sin(t / 4)) for t in range(41)])
way({"highway": "motorway", "name": "A1"}, [(lat0 - 0.012 + t * 0.0012, lon0 - 0.02 + t * 0.002) for t in range(21)])
way({"waterway": "river", "name": "Fiume"}, [(lat0 + 0.004 * math.sin(t / 5) - 0.006, lon0 - 0.02 + t * 0.001) for t in range(41)])
way({"leisure": "park"}, [(lat0 + 0.002 + 0.003 * math.sin(a), lon0 + 0.004 + 0.004 * math.cos(a)) for a in [k / 20 * 2 * math.pi for k in range(20)]], True)
way({"natural": "water"}, [(lat0 + 0.0025 + 0.0008 * math.sin(a), lon0 + 0.004 + 0.0012 * math.cos(a)) for a in [k / 16 * 2 * math.pi for k in range(16)]], True)
for k in range(300):
    a = lat0 + random.uniform(-0.008, 0.008); b = lon0 + random.uniform(-0.012, 0.012); s = 0.00012
    way({"building": "yes"}, [(a, b), (a + s, b), (a + s, b + s * 1.5), (a, b + s * 1.5)], True)
for k in range(40):
    a = lat0 + random.uniform(-0.008, 0.008); b = lon0 + random.uniform(-0.012, 0.012)
    way({"highway": "footway"}, [(a, b), (a + 0.0006, b + 0.0009)])

with open(sys.argv[1], "w", encoding="utf-8") as f:
    f.write('<?xml version="1.0" encoding="UTF-8"?>\n<osm version="0.6">\n')
    for i, la, lo in nodes:
        f.write('<node id="%d" version="1" lat="%.7f" lon="%.7f"/>\n' % (i, la, lo))
    for i, ids, tags in ways:
        f.write('<way id="%d" version="1">' % i + "".join('<nd ref="%d"/>' % n for n in ids))
        f.write("".join("<tag k=%s v=%s/>" % (quoteattr(k), quoteattr(v)) for k, v in tags.items()) + "</way>\n")
    f.write("</osm>\n")

"""Writes map.h: World Clock's map, and where its cities are on it.

    python3 map.py ne_110m_land.geojson

The land is Natural Earth's 1:110m land (https://www.naturalearthdata.com, public domain), in Miller's projection. The
cities are the charm's time zones (muse_tz.c), where the time zone database has them (zone.tab, public domain).
"""
import json
import math
import pathlib
import re
import sys

HERE = pathlib.Path(__file__).parent
ZONES = HERE / "../../esp32/components/muse/muse_tz.c"
PLACES = pathlib.Path("/usr/share/zoneinfo/zone.tab")
WIDTH, HEIGHT, TOP = 960, 392, 22   # pixels; TOP: how much of the map is above the screen
FINE = 4                            # samples across a pixel, and down it
NORTH = 79


def miller(latitude):
    return 1.25 * math.log(math.tan(math.pi / 4 + 0.4 * math.radians(latitude)))


def y_of(latitude):
    return (miller(NORTH) - miller(latitude)) * WIDTH / (2 * math.pi) - TOP


def latitude_at(y):
    m = miller(NORTH) - (y + TOP) * 2 * math.pi / WIDTH
    return math.degrees(2.5 * (math.atan(math.exp(0.8 * m)) - math.pi / 4))


def x_of(longitude):
    return (longitude + 180) / 360 * WIDTH


def coverage(land):
    """How much of each pixel is land, 0 to 3."""
    edges = [[] for _ in range(HEIGHT * FINE)]
    for feature in land["features"]:
        for ring in feature["geometry"]["coordinates"]:
            points = [(x_of(x) * FINE, y_of(max(-60, min(82, y))) * FINE) for x, y in ring]
            for (x0, y0), (x1, y1) in zip(points, points[1:]):
                if y0 > y1:
                    x0, y0, x1, y1 = x1, y1, x0, y0
                for row in range(max(0, math.ceil(y0 - 0.5)), min(len(edges), math.ceil(y1 - 0.5))):
                    edges[row].append(x0 + (row + 0.5 - y0) * (x1 - x0) / (y1 - y0))
    rows = []
    for y in range(HEIGHT):
        count = [0] * WIDTH
        for crossings in edges[y * FINE:(y + 1) * FINE]:
            crossings.sort()
            for start, end in zip(crossings[::2], crossings[1::2]):
                for x in range(max(0, round(start)), min(WIDTH * FINE, round(end))):
                    count[x // FINE] += 1
        rows.append([round(c * 3 / FINE**2) for c in count])
    return rows


def runs(row):
    """As ui_plot_runs has them."""
    out, start = [], 0
    for x in range(1, len(row) + 1):
        if x == len(row) or row[x] != row[start]:
            out.append(row[start] << 12 | x - start)
            start = x
    return out


def degrees(text):
    sign, digits = text[0], text[1:]
    whole = len(digits) - (2 if len(digits) < 6 else 4)
    value = int(digits[:whole]) + int(digits[whole:whole + 2]) / 60
    return -value if sign == "-" else value


def cities():
    places = {}
    for line in PLACES.read_text().splitlines():
        if not line.startswith("#"):
            _, where, name = line.split("\t")[:3]
            places[name] = [degrees(part) for part in re.fullmatch(r"([+-]\d+)([+-]\d+)", where).groups()]
    for name in re.findall(r'^    \{ "([^"]+)"', ZONES.read_text(), re.M):
        if name in places:
            value = 2166136261
            for c in name.encode():
                value = (value ^ c) * 16777619 % 2**32
            latitude, longitude = places[name]
            yield value, latitude, longitude, name
        elif not name.startswith("Etc/"):
            sys.exit(f"{name} isn't in {PLACES}")


def lines(values, per_line=24):
    return "\n".join("    " + " ".join(f"{v}," for v in values[i:i + per_line]) for i in range(0, len(values), per_line))


def main():
    rows = [runs(row) for row in coverage(json.load(open(sys.argv[1])))]
    slopes = [round(math.tan(math.radians(latitude_at(y + 0.5))) * 4096) for y in range(HEIGHT)]
    table = "\n".join(f"    {{{value:#010x}u, {round(la * 10)}, {round(x_of(lo))}, {round(y_of(la))}}},   /* {name} */"
                      for value, la, lo, name in cities())
    (HERE / "map.h").write_text(f"""/* Made by map.py. */
enum {{ MAP_WIDTH = {WIDTH}, MAP_HEIGHT = {HEIGHT}, MAP_EQUATOR = {round(y_of(0))} }};

/* Each zone's city: its name's hash (hash_of), its latitude in tenths of a degree, and its place on the map. */
static const struct {{
    uint32_t hash;
    int16_t latitude, x, y;
}} PLACES[] = {{
{table}
}};

/* Each row's latitude: its tangent, times 4096. */
static const int16_t SLOPES[MAP_HEIGHT] = {{
{lines(slopes, 20)}
}};

/* The runs of ui_plot_runs: how much of each pixel is land, in thirds. */
static const uint16_t LAND[] = {{
{lines(sum(rows, []), 20)}
}};
""")
    print(f"{2 * sum(map(len, rows))} bytes of land, {table.count(chr(10)) + 1} cities")


if __name__ == "__main__":
    main()

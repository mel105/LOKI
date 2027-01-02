#!/usr/bin/env python3
"""Generate the synthetic sample data in samples/INPUT/.

All series are synthetic (fixed random seed), so the output is reproducible
and contains no real measurements. Run from anywhere:

    python3 tools/samples/make_samples.py

Only the Python standard library is used.
"""

import datetime as dt
import math
import pathlib
import random

SEED = 20261221
OUT_DIR = pathlib.Path(__file__).resolve().parents[2] / "samples" / "INPUT"

GPS_EPOCH_UNIX = 315964800   # 1980-01-06 00:00:00 UTC
GPS_UTC_LEAP_S = 18          # GPS - UTC since 2017

# WGS84 ellipsoid
WGS84_A = 6378137.0
WGS84_F = 1.0 / 298.257223563


def gpst_seconds(t_utc: dt.datetime) -> float:
    """GPS total seconds for a UTC time after 2017."""
    unix = t_utc.replace(tzinfo=dt.timezone.utc).timestamp()
    return unix - GPS_EPOCH_UNIX + GPS_UTC_LEAP_S


def geod2ecef(lat_deg: float, lon_deg: float, h: float, flattening: float = WGS84_F):
    lat, lon = math.radians(lat_deg), math.radians(lon_deg)
    e2 = flattening * (2.0 - flattening)
    n = WGS84_A / math.sqrt(1.0 - e2 * math.sin(lat) ** 2)
    return ((n + h) * math.cos(lat) * math.cos(lon),
            (n + h) * math.cos(lat) * math.sin(lon),
            (n * (1.0 - e2) + h) * math.sin(lat))


def write(name: str, header: list, rows: list) -> None:
    path = OUT_DIR / name
    with path.open("w", newline="\n") as f:
        for line in header:
            f.write(line + "\n")
        for line in rows:
            f.write(line + "\n")
    print(f"{path.relative_to(OUT_DIR.parents[1])}: {len(rows)} rows")


def clim_daily(rng: random.Random) -> None:
    """Daily temperature-like series 2000-2014 with one shift and outliers."""
    start, end = dt.date(2000, 1, 1), dt.date(2014, 12, 31)
    shift_date = dt.date(2008, 7, 1)
    outliers = {dt.date(2003, 2, 11): 12.0, dt.date(2006, 8, 3): -11.0,
                dt.date(2010, 5, 20): 13.0, dt.date(2012, 11, 7): -12.0}
    rows, ar, d = [], 0.0, start
    while d <= end:
        doy = d.timetuple().tm_yday
        years = (d - start).days / 365.25
        ar = 0.6 * ar + rng.gauss(0.0, 1.5)
        v = 9.0 + 0.03 * years + 9.0 * math.sin(2.0 * math.pi * (doy - 110) / 365.25) + ar
        if d >= shift_date:
            v += 1.5
        v += outliers.get(d, 0.0)
        rows.append(f"{d.isoformat()} 00:00:00 {v:.3f}")
        d += dt.timedelta(days=1)
    write("clim_daily.txt", [
        "% LOKI sample data -- synthetic daily series (not real measurements)",
        "% Columns: DATE TIME VALUE",
        "% Model: 9 + 0.03/yr trend + 9*sin(annual) + AR(1) phi=0.6 sd=1.5",
        "% Shift: +1.5 from 2008-07-01 | Outliers: 2003-02-11, 2006-08-03, 2010-05-20, 2012-11-07",
    ], rows)


def speed_profile(t: float) -> float:
    """Train speed [m/s]: stop, accelerate, cruise, brake, stop (900 s)."""
    v_max = 25.0
    if t < 60.0:
        return 0.0
    if t < 240.0:
        return v_max * 0.5 * (1.0 - math.cos(math.pi * (t - 60.0) / 180.0))
    if t < 600.0:
        return v_max
    if t < 780.0:
        return v_max * 0.5 * (1.0 + math.cos(math.pi * (t - 600.0) / 180.0))
    return 0.0


def sensor_1hz(rng: random.Random) -> None:
    """1 Hz speed sensors (wheel + radar) with one wheel-slip spike."""
    t0 = dt.datetime(2024, 3, 15, 8, 0, 0)
    rows = []
    for i in range(900):
        v = speed_profile(float(i))
        wheel = v + rng.gauss(0.0, 0.05)
        if 400 <= i < 405:
            wheel += 4.0
        radar = v + 0.1 + rng.gauss(0.0, 0.1)
        g = gpst_seconds(t0 + dt.timedelta(seconds=i))
        rows.append(f"{g:.0f};{wheel:.4f};{radar:.4f}")
    write("sensor_1hz.txt", [
        "% LOKI sample data -- synthetic train speed sensors (not real measurements)",
        "% Columns: GPST[s];WHEEL_SPEED[m/s];RADAR_SPEED[m/s]",
        "% Rate: 1 Hz | Duration: 900 s | Wheel slip spike at t=400-404 s",
    ], rows)


def train_multivariate(rng: random.Random) -> None:
    """ECEF track (GPST) and speed sensors (UTC) of the same synthetic train."""
    t0 = dt.datetime(2024, 3, 15, 8, 0, 0)
    lat0, lon0, h0 = 49.0, 16.0, 250.0
    heading = math.radians(60.0)
    m_per_deg_lat = 111132.0
    m_per_deg_lon = 111320.0 * math.cos(math.radians(lat0))
    xyz_rows, spd_rows, s = [], [], 0.0
    for i in range(900):
        v = speed_profile(float(i))
        s += v
        lat = lat0 + s * math.cos(heading) / m_per_deg_lat
        lon = lon0 + s * math.sin(heading) / m_per_deg_lon
        x, y, z = geod2ecef(lat, lon, h0)
        x += rng.gauss(0.0, 0.02)
        y += rng.gauss(0.0, 0.02)
        z += rng.gauss(0.0, 0.02)
        t = t0 + dt.timedelta(seconds=i)
        xyz_rows.append(f"{gpst_seconds(t):.3f} {x:.4f} {y:.4f} {z:.4f}")
        spd_rows.append(f"{t:%Y-%m-%d %H:%M:%S} {v + rng.gauss(0.0, 0.05):.4f} "
                        f"{v + 0.1 + rng.gauss(0.0, 0.1):.4f} {v + rng.gauss(0.0, 0.03):.4f}")
    write("train_xyz.txt", [
        "% LOKI sample data -- synthetic train ECEF coordinates (not real measurements)",
        "% Columns: GPST[s] X[m] Y[m] Z[m]",
        "% Rate: 1 Hz | Start: lat=49.0 lon=16.0 h=250 m, heading 60 deg",
    ], xyz_rows)
    write("train_speed.txt", [
        "% LOKI sample data -- synthetic train speed sensors (not real measurements)",
        "% Columns: DATE TIME WHEEL_SPEED[m/s] RADAR_SPEED[m/s] GNSS_SPEED[m/s]",
        "% Rate: 1 Hz | Time: UTC (same epochs as train_xyz.txt)",
    ], spd_rows)


def spatial_points(rng: random.Random) -> None:
    """Scattered 2-D points in a 10 x 10 km field with two smooth variables."""
    rows = []
    for _ in range(80):
        x, y = rng.uniform(0.0, 10000.0), rng.uniform(0.0, 10000.0)
        thk = 30.0 + 5.0 * math.sin(x / 3000.0) * math.cos(y / 4000.0) + 0.0005 * x + rng.gauss(0.0, 0.3)
        por = 14.7 + 1.2 * math.cos(x / 2500.0) + 0.0001 * y + rng.gauss(0.0, 0.1)
        rows.append(f"{x:.1f} {y:.1f} {thk:.4f} {por:.4f}")
    # One point without the first variable to exercise no-data handling.
    rows.append("5000.0 5000.0 -999.9999 14.9000")
    write("spatial_points.dat", [
        "# LOKI sample data -- synthetic scattered field (not real measurements)",
        "# Columns: X[m] Y[m] THK[m] POR[%]",
        "# No-data value: -999.9999",
    ], rows)


def geodesy_points(rng: random.Random) -> None:
    """ECEF points with positive-definite covariances (upper triangle, mm^2)."""
    sites = [(48.0, 17.0, 150.0), (50.0, 14.5, 300.0), (49.2, 16.6, 240.0),
             (48.7, 21.2, 210.0), (48.2, 16.4, 180.0), (49.2, 18.7, 350.0),
             (48.3, 18.1, 160.0), (47.5, 19.0, 120.0)]
    rows = []
    for lat, lon, h in sites:
        x, y, z = geod2ecef(lat, lon, h)
        sx, sy, sz = (rng.uniform(25.0, 35.0) for _ in range(3))
        c01, c02, c12 = 0.05 * sx * sy, 0.08 * sx * sz, 0.04 * sy * sz
        rows.append(f"{x:.4f};{y:.4f};{z:.4f};{sx*sx:.0f};{c01:.0f};{c02:.0f};"
                    f"{sy*sy:.0f};{c12:.0f};{sz*sz:.0f}")
    write("ecef_points.csv", [
        "# LOKI sample data -- synthetic ECEF points with covariance (not real stations)",
        "# X[m];Y[m];Z[m];C00;C01;C02;C11;C12;C22",
    ], rows)


def direct_lines(rng: random.Random) -> None:
    """Measured lines: start point, azimuth, distance and their accuracy."""
    rows = []
    for k in range(6):
        lat, lon = 48.6 + rng.uniform(-0.02, 0.02), 19.1 + rng.uniform(-0.03, 0.03)
        azimuth, distance = 60.0 * k + rng.uniform(0.0, 40.0), rng.uniform(800.0, 3500.0)
        sn, se = rng.uniform(5.0, 10.0), rng.uniform(5.0, 10.0)
        rows.append(f"{lat:.9f};{lon:.9f};{rng.uniform(300, 500):.3f};{azimuth:.6f};{distance:.4f};"
                    f"{rng.uniform(1.0, 5.0):.2f};{2.0 + 2e-3 * distance:.2f};"
                    f"{sn:.1f};{se:.1f};15.0;{rng.uniform(-0.5, 0.5):.2f};0;0")
    write("direct_lines.csv", [
        "# LOKI sample data -- synthetic measured lines (not real points)",
        "# lat[deg];lon[deg];h[m];azimuth[deg];distance[m];s_azimuth[arcsec];s_distance[mm];"
        "s_north[mm];s_east[mm];s_h[mm];r_ne;r_nh;r_eh",
    ], rows)


def long_lines() -> None:
    """Points far from each other, the geodesic and the loxodrome between them differ."""
    points = [(48.15, 17.11), (35.68, 139.69), (37.77, -122.42), (-33.45, -70.67), (48.15, 17.11)]
    write("long_lines.csv", [
        "# LOKI sample data -- rounded positions of Bratislava, Tokyo, San Francisco, Santiago",
        "# lat[deg];lon[deg];h[m]",
    ], [f"{lat:.2f};{lon:.2f};0" for lat, lon in points])


def polygon_vertices(rng: random.Random) -> None:
    """Vertices of a parcel of about 9 ha with standard deviations and correlations."""
    rows = []
    for k in range(9):
        t = 2.0 * math.pi * k / 9.0
        r = rng.uniform(130.0, 220.0)
        lat = 48.72 + r * math.sin(t) / 111200.0
        lon = 19.14 + r * math.cos(t) / (111320.0 * math.cos(math.radians(48.72)))
        rows.append(f"{lat:.9f};{lon:.9f};400.000;{rng.uniform(15.0, 25.0):.1f};"
                    f"{rng.uniform(15.0, 25.0):.1f};30.0;0;0;0")
    write("polygon_vertices.csv", [
        "# LOKI sample data -- synthetic parcel (not a real one)",
        "# lat[deg];lon[deg];h[m];s_north[mm];s_east[mm];s_h[mm];r_ne;r_nh;r_eh",
    ], rows)


def helmert_points(rng: random.Random) -> None:
    """The same network in two geocentric systems, point 5 with a gross error."""
    shift = (485.0, 169.5, 483.8)
    rx, ry, rz = (math.radians(a / 3600.0) for a in (-7.8, -4.4, -4.1))
    scale = 1.0 - 3.0e-6
    source, target = [], []
    for k in range(1, 13):
        lat, lon = 48.7 + rng.uniform(-0.8, 0.8), 19.5 + rng.uniform(-2.2, 2.2)
        x, y, z = geod2ecef(lat, lon, rng.uniform(150.0, 900.0))
        # Rz * Ry * Rx of so small angles; the neglected products are below 0.01 m.
        moved = [shift[0] + scale * (x - rz * y + ry * z),
                 shift[1] + scale * (rz * x + y - rx * z),
                 shift[2] + scale * (-ry * x + rx * y + z)]
        if k == 5:
            moved[1] += 0.35
        for rows, xyz, low, high in ((source, (x, y, z), 20.0, 40.0),
                                     (target, moved, 5.0, 12.0)):
            if rows is target and k > 9:
                continue
            sigma = [rng.uniform(low, high) for _ in range(3)]
            noisy = [v + 0.001 * rng.gauss(0.0, s) for v, s in zip(xyz, sigma)]
            rows.append(f"P{k:02d};" + ";".join(f"{v:.4f}" for v in noisy) + ";"
                        + ";".join(f"{s:.1f}" for s in sigma) + ";0;0;0")
    for name, rows, text in (("network_old.csv", source, "old system, 12 points"),
                             ("network_new.csv", target, "new system, 9 of the points")):
        write(name, [
            f"# LOKI sample data -- synthetic network (not real points), {text}",
            "# point;X[m];Y[m];Z[m];s_x[mm];s_y[mm];s_z[mm];r_xy;r_xz;r_yz",
        ], rows)


def site_points(rng: random.Random) -> None:
    """A building site in its own axes and in a national plane, Y west and X south."""
    angle, scale = math.radians(137.0), 1.0 - 1.0e-4
    local, plan = [], []
    for k in range(1, 11):
        x, y = rng.uniform(0.0, 320.0), rng.uniform(0.0, 180.0)
        moved = (412350.0 + scale * (math.cos(angle) * x - math.sin(angle) * y),
                 1234870.0 + scale * (math.sin(angle) * x + math.cos(angle) * y))
        for rows, point, sigma in ((local, (x, y), 5.0), (plan, moved, 12.0)):
            if rows is plan and k > 6:
                continue
            noisy = [v + 0.001 * rng.gauss(0.0, sigma) for v in point]
            rows.append(f"{100 + k};{noisy[0]:.4f};{noisy[1]:.4f};{sigma:.1f};{sigma:.1f};0")
    for name, rows, text in (("site_local.csv", local, "own axes of the site, 10 points"),
                             ("site_map.csv", plan, "national plane, 6 of the points")):
        write(name, [
            f"# LOKI sample data -- synthetic building site (not real points), {text}",
            "# point;X[m];Y[m];s_x[mm];s_y[mm];r_xy" if rows is local
            else "# point;Y[m];X[m];s_y[mm];s_x[mm];r_yx",
        ], rows)


def levelling(rng: random.Random) -> None:
    """Levelling network with 3 known and 7 unknown heights, one line with a gross error."""
    plan = {"B1": (0.0, 0.0), "B2": (9.1, 7.4), "B3": (0.6, 8.2), "N1": (2.4, 1.1),
            "N2": (5.2, 0.3), "N3": (8.3, 2.0), "N4": (1.2, 4.3), "N5": (4.4, 3.9),
            "N6": (7.2, 4.8), "N7": (4.1, 7.6)}
    heights = {name: 210.0 + rng.uniform(0.0, 95.0) for name in plan}
    known = {"B1": 0.0, "B2": 0.0, "B3": 2.0}       # sigma [mm], 0 = fixed
    lines = [("B1", "N1"), ("N1", "N2"), ("N2", "N3"), ("N3", "N6"), ("N6", "B2"), ("B2", "N7"),
             ("N7", "B3"), ("B3", "N4"), ("N4", "B1"), ("N1", "N5"), ("N2", "N5"), ("N4", "N5"),
             ("N5", "N6"), ("N5", "N7"), ("N3", "N5")]
    rows = []
    for a, b in lines:
        length = 1.25 * math.dist(plan[a], plan[b])
        difference = heights[b] - heights[a] + 0.001 * rng.gauss(0.0, 1.5) * math.sqrt(length)
        if (a, b) == ("N5", "N6"):
            difference += 0.060
        rows.append(f"{a};{b};{difference:.5f};{length:.2f}")
    write("levelling_lines.csv", [
        "# LOKI sample data -- synthetic levelling network (not real points), 1.5 mm for 1 km",
        "# from;to;height difference[m];length[km]",
    ], rows)
    rows = []
    for name, (x, y) in plan.items():
        cells = ["", ""]
        if name in known:
            h = heights[name] + 0.001 * rng.gauss(0.0, known[name])
            cells = [f"{h:.4f}", f"{known[name]:.1f}"]
        rows.append(";".join([name, *cells, f"{480000 + 1000 * x:.0f}", f"{5390000 + 1000 * y:.0f}"]))
    write("levelling_points.csv", [
        "# LOKI sample data -- synthetic levelling network, 3 known heights (sigma 0 = fixed)",
        "# point;height[m];sigma[mm];E[m];N[m]",
    ], rows)


def horizontal_network(rng: random.Random) -> None:
    """Directions, distances and GNSS vectors in a plane, one distance with a gross error."""
    plan = {"A": (480120.0, 5390080.0), "B": (481930.0, 5390310.0), "C": (480310.0, 5391760.0),
            "T1": (480860.0, 5390620.0), "T2": (481480.0, 5390940.0), "T3": (480940.0, 5391370.0),
            "T4": (481720.0, 5391650.0)}
    sights = [("A", "B"), ("A", "T1"), ("A", "C"), ("B", "A"), ("B", "T1"), ("B", "T2"), ("B", "T4"),
              ("C", "A"), ("C", "T1"), ("C", "T3"), ("T1", "A"), ("T1", "B"), ("T1", "T2"),
              ("T1", "T3"), ("T1", "C"), ("T2", "B"), ("T2", "T1"), ("T2", "T3"), ("T2", "T4"),
              ("T3", "C"), ("T3", "T1"), ("T3", "T2"), ("T3", "T4"), ("T4", "B"), ("T4", "T2"),
              ("T4", "T3")]
    direction_sigma, zero = 1.0, {name: rng.uniform(0.0, 400.0) for name in plan}
    rows = []
    for a, b in sights:
        dx, dy = (plan[b][i] - plan[a][i] for i in range(2))
        reading = math.degrees(math.atan2(dx, dy)) / 0.9 - zero[a]
        reading += 0.001 * rng.gauss(0.0, direction_sigma)
        rows.append(f"direction;{a};{b};{reading % 400.0:.4f};{direction_sigma:.1f}")
    for a, b in sights:
        length = math.dist(plan[a], plan[b])
        if (b, a) in sights and a > b or length > 1700.0:
            continue
        sigma = math.hypot(2.0, 0.002 * length)
        measured = length + 0.001 * rng.gauss(0.0, sigma) + (0.05 if (a, b) == ("T1", "T2") else 0.0)
        rows.append(f"distance;{a};{b};{measured:.4f}")
    for a, b in (("A", "T2"), ("C", "T4")):
        dx, dy = (plan[b][i] - plan[a][i] + 0.001 * rng.gauss(0.0, 4.0) for i in range(2))
        rows.append(f"vector;{a};{b};{dx:.4f};{dy:.4f};4.0;4.0;0")
    write("horizontal_measurements.csv", [
        "# LOKI sample data -- synthetic horizontal network (not real points)",
        "# direction;station;target;value[gon];sigma[mgon]",
        "# distance;from;to;value[m]            (accuracy from the config: 2 mm + 2 ppm)",
        "# vector;from;to;dE[m];dN[m];s_E[mm];s_N[mm];correlation",
    ], rows)
    write("horizontal_points.csv", [
        "# LOKI sample data -- synthetic horizontal network, 3 known points",
        "# point;role;E[m];N[m];s_E[mm];s_N[mm];correlation",
    ], [f"{name};{role};{plan[name][0]:.4f};{plan[name][1]:.4f}{accuracy}"
        for name, role, accuracy in (("A", "fixed", ""), ("B", "fixed", ""),
                                     ("C", "weighted", ";5.0;5.0;0"))])


def spatial_network() -> None:
    """Total station, levelling and GNSS in the mountains, one zenith angle with a gross error."""
    rng = random.Random(SEED + 1)           # the other samples must not change
    points = {"G1": (49.1462, 20.0810, 1012.0), "G2": (49.1581, 20.0995, 1187.0),
              "G3": (49.1428, 20.1052, 1064.0), "P1": (49.1499, 20.0901, 1101.0),
              "P2": (49.1534, 20.0880, 1236.0), "P3": (49.1467, 20.0968, 1049.0),
              "P4": (49.1520, 20.1040, 1142.0), "P5": (49.1555, 20.0931, 1318.0)}
    stations = {"G1": ("P1", "P2", "P3", "G3"), "G2": ("P1", "P4", "P5", "P3"),
                "G3": ("G1", "P3", "P4", "P1"), "P1": ("G1", "G2", "G3", "P2", "P3", "P5", "P4"),
                "P2": ("G1", "P1", "P5"), "P3": ("G1", "G3", "P1", "P4", "G2"),
                "P4": ("G2", "G3", "P1", "P3", "P5"), "P5": ("G2", "P1", "P2", "P4")}
    radius, refraction = 6371000.0, 0.17
    xyz = {p: geod2ecef(*c, flattening=1.0 / 298.257222101) for p, c in points.items()}

    def axes(name):
        lat, lon = (math.radians(v) for v in points[name][:2])
        return ((-math.sin(lon), math.cos(lon), 0.0),
                (-math.sin(lat) * math.cos(lon), -math.sin(lat) * math.sin(lon), math.cos(lat)),
                (math.cos(lat) * math.cos(lon), math.cos(lat) * math.sin(lon), math.sin(lat)))

    rows = []
    for a, targets in stations.items():
        zero, instrument = rng.uniform(0.0, 400.0), round(rng.uniform(1.45, 1.70), 3)
        for b in targets:
            target = round(rng.uniform(1.30, 1.80), 3)
            d = [xyz[b][i] - xyz[a][i] + target * axes(b)[2][i] - instrument * axes(a)[2][i]
                 for i in range(3)]
            e, n, u = (sum(x * y for x, y in zip(axis, d)) for axis in axes(a))
            slope = math.sqrt(e * e + n * n + u * u)
            direction = math.degrees(math.atan2(e, n)) / 0.9 - zero + rng.gauss(0.0, 0.0008)
            zenith = (math.degrees(math.acos(u / slope) - refraction * slope / (2.0 * radius)) / 0.9
                      + rng.gauss(0.0, 0.0012) + (0.015 if (a, b) == ("P4", "P1") else 0.0))
            slope += 0.001 * rng.gauss(0.0, math.hypot(1.5, 0.002 * slope))
            rows += [f"direction;{a};{b};{direction % 400.0:.4f}",
                     f"zenith;{a};{b};{zenith:.4f};;{instrument:.3f};{target:.3f}",
                     f"distance;{a};{b};{slope:.4f};;{instrument:.3f};{target:.3f}"]
    for a, b in (("G1", "P1"), ("P1", "P3"), ("P3", "G3")):
        rows.append(f"height;{a};{b};{points[b][2] - points[a][2] + rng.gauss(0.0, 0.0015):.4f};1.5")
    for a, b in (("G1", "P5"), ("G3", "P4")):
        d = ";".join(f"{xyz[b][i] - xyz[a][i] + rng.gauss(0.0, 0.004):.4f}" for i in range(3))
        rows.append(f"vector;{a};{b};{d};4.0;4.0;4.0;0;0;0")
    write("spatial_measurements.csv", [
        "# LOKI sample data -- synthetic network in space (not real points)",
        "# direction;station;target;value[gon]               (accuracy from the config)",
        "# zenith;station;target;value[gon];sigma[mgon];instrument[m];target[m]",
        "# distance;station;target;slope[m];sigma[mm];instrument[m];target[m]",
        "# height;from;to;levelled difference[m];sigma[mm]",
        "# vector;from;to;dX[m];dY[m];dZ[m];s_X[mm];s_Y[mm];s_Z[mm];correlations",
    ], rows)
    write("spatial_points.csv", [
        "# LOKI sample data -- synthetic network in space, 3 known points",
        "# point;role;latitude[deg];longitude[deg];height[m];s_E[mm];s_N[mm];s_U[mm]",
    ], [";".join([p, role, *(f"{v:.9f}" for v in points[p][:2]), f"{points[p][2]:.4f}"]) + accuracy
        for p, role, accuracy in (("G1", "fixed", ""), ("G2", "fixed", ""),
                                  ("G3", "weighted", ";4.0;4.0;8.0"))])


def plan_of_network() -> None:
    """Plan of a survey of a dam: nothing is measured yet, so there are no values and no noise."""
    points = (("A", "fixed", 1000, 5000, 320), ("B", "weighted", 1390, 5030, 342),
              ("S1", "new", 1060, 5260, 331), ("S2", "new", 1330, 5290, 338),
              ("D1", "new", 1090, 5410, 352), ("D2", "new", 1150, 5430, 352),
              ("D3", "new", 1210, 5436, 352), ("D4", "new", 1270, 5430, 352),
              ("D5", "new", 1330, 5410, 352))
    stations = {"A": ("B", "S1", "S2"), "B": ("A", "S1", "S2"),
                "S1": ("A", "B", "S2", "D1", "D2", "D3", "D4"),
                "S2": ("A", "B", "S1", "D2", "D3", "D4", "D5")}
    rows = []
    for a, targets in stations.items():
        for b in targets:
            # Pillars have forced centring, prisms on the dam are at the points.
            target = "0.000" if b.startswith("D") else "0.250"
            rows += [f"direction;{a};{b}", f"zenith;{a};{b};;;0.250;{target}",
                     f"distance;{a};{b};;;0.250;{target}"]
    rows += ["height;A;S1;;0.8", "height;S1;S2;;0.8"]
    write("dam_measurements.csv", [
        "# LOKI sample data -- plan of a survey of a synthetic dam, the values are empty",
        "# direction;station;target                         (accuracy from the config)",
        "# zenith;station;target;;sigma[mgon];instrument[m];target[m]",
        "# distance;station;target;;sigma[mm];instrument[m];target[m]",
        "# height;from;to;;sigma[mm]",
    ], rows)
    write("dam_points.csv", [
        "# LOKI sample data -- approximate coordinates of a synthetic dam",
        "# point;role;E[m];N[m];height[m];s_E[mm];s_N[mm];s_U[mm]",
    ], [f"{p};{role};{e};{n};{h}" + (";2.0;2.0;3.0" if role == "weighted" else "")
        for p, role, e, n, h in points])


def deformation(rng: random.Random) -> None:
    """Two epochs of a synthetic network; a slope with 4 points moved, epoch 2 is turned a little."""
    plan = {"1": (0.0, 0.0), "2": (420.0, -60.0), "3": (850.0, 40.0), "4": (-90.0, 390.0),
            "5": (330.0, 340.0), "6": (640.0, 420.0), "7": (960.0, 430.0), "8": (60.0, 800.0),
            "9": (480.0, 720.0), "10": (830.0, 790.0), "11": (330.0, 1090.0), "12": (700.0, 1130.0)}
    moved = {"5": (0.012, -0.021), "6": (0.019, -0.034), "9": (0.009, -0.016), "10": (0.011, -0.012)}
    turn, sigma, rho = 12.0e-6, 2.0, 0.2
    epochs = ([], [])
    for name, (x, y) in plan.items():
        dx, dy = moved.get(name, (0.0, 0.0))
        true = ((x, y), (x + dx + turn * y + 0.018, y + dy - turn * x - 0.007))
        for rows, (px, py) in zip(epochs, true):
            a, b = rng.gauss(0.0, 1.0), rng.gauss(0.0, 1.0)
            px += 0.001 * sigma * a
            py += 0.001 * sigma * (rho * a + math.sqrt(1.0 - rho * rho) * b)
            rows.append(f"{name};{481000.0 + px:.4f};{5390000.0 + py:.4f};{sigma};{sigma};{rho}")
    for number, rows in enumerate(epochs, start=1):
        write(f"deformation_epoch{number}.csv", [
            f"# LOKI sample data -- synthetic slope, epoch {number} (not real points)",
            "# point;E[m];N[m];s_E[mm];s_N[mm];correlation",
        ], rows)


def crust_load() -> None:
    """Synthetic reservoir: 25 m of water everywhere, 35 m more in the deep part at the dam."""
    lake = [(0, 0), (700, 150), (1500, 1100), (2700, 1500), (3900, 2600), (5300, 3000), (6400, 4100),
            (6100, 4400), (5000, 3600), (3600, 3300), (2300, 2300), (900, 1900), (-100, 800)]
    deep = [(100, 150), (650, 350), (1400, 1250), (2500, 1700), (2300, 2000), (950, 1650), (100, 750)]
    rows = []
    for name, height, vertices in (("lake", 25.0, lake), ("deep part", 35.0, deep)):
        for i, (x, y) in enumerate(vertices):
            rows.append(f"{name};{481000 + x};{5390000 + y}" + (f";{height}" if i == 0 else ""))
    write("load_reservoir.csv", [
        "# LOKI sample data -- synthetic water reservoir (not a real one)",
        "# Areas lie on each other: the deep part has 25 m + 35 m of water.",
        "# load;E[m];N[m];height[m];density[kg/m3], both only in the first line of an area",
    ], rows)
    points = {"dam": (-60, 350), "bridge": (3100, 2150), "north": (1200, 4200), "east": (6900, 1500),
              "town": (12500, 5200), "hill": (-9000, -7500)}
    write("load_points.csv", [
        "# LOKI sample data -- points around the synthetic reservoir",
        "# point;E[m];N[m]",
    ], [f"{name};{481000 + x};{5390000 + y}" for name, (x, y) in points.items()])


def mining() -> None:
    """Three synthetic panels of a coal seam mined one after another, points on a line across them."""
    rows = []
    for k, (start, end) in enumerate((("2024-02-01", "2025-01-15"), ("2025-03-01", "2026-02-15"),
                                      ("2026-04-01", "2027-03-15"))):
        x = 481200 + 240 * k
        corners = ((x, 5390300), (x + 220, 5390300), (x + 220, 5391250), (x, 5391250))
        for i, (a, b) in enumerate(corners):
            rows.append(f"panel {k + 1};{a};{b}" + (f";2.4;{480 + 15 * k};{start};{end}" if i == 0 else ""))
    write("mining_panels.csv", [
        "# LOKI sample data -- synthetic coal mine (not a real one)",
        "# The face starts at the first side of a panel (first and second vertex).",
        "# panel;E[m];N[m];thickness[m];depth[m];start;end;subsidence factor, values in the first line",
    ], rows)
    write("mining_points.csv", [
        "# LOKI sample data -- points on a road across the synthetic panels",
        "# point;E[m];N[m]",
    ], [f"R{i + 1};{480900 + 130 * i};{5390700 + 20 * i}" for i in range(10)])


def tectonic_plates() -> None:
    """Velocities of synthetic stations on three rigid plates, three of them move differently."""
    rng = random.Random(20270101)
    a, e2 = 6378137.0, 0.00669438002290
    mm_per_mas = 1000.0 * math.pi / (180.0 * 3600.0 * 1000.0)
    plates = {      # rotation [mas/yr], box of the stations, count
        "EURASIA": ((-0.085, -0.519, 0.753), (46, 60, -3, 45), 14),
        "AFRICA": ((0.090, -0.585, 0.717), (-32, 28, -8, 28), 10),
        "NORTH_AMERICA": ((0.045, -0.666, -0.098), (30, 48, -98, -68), 9)}
    places = {"Bratislava": (48.15, 17.11), "Kosice": (48.72, 21.26), "Lisbon": (38.72, -9.14)}
    odd = {"E05": (1.9, -2.3), "A03": (-2.6, 1.2), "N07": (0.4, 3.1)}      # [mm/yr]

    def velocity(w, lat, lon):
        b, l = math.radians(lat), math.radians(lon)
        n = a / math.sqrt(1 - e2 * math.sin(b) ** 2)
        p = (n * math.cos(b) * math.cos(l), n * math.cos(b) * math.sin(l), n * (1 - e2) * math.sin(b))
        v = [mm_per_mas * (w[i - 2] * p[i - 1] - w[i - 1] * p[i - 2]) for i in range(3)]
        return (-math.sin(l) * v[0] + math.cos(l) * v[1],
                -math.sin(b) * (math.cos(l) * v[0] + math.sin(l) * v[1]) + math.cos(b) * v[2])

    rows = []
    for plate, (w, (south, north, west, east), count) in plates.items():
        for i in range(count):
            name = f"{plate[0]}{i + 1:02d}"
            lat, lon = rng.uniform(south, north), rng.uniform(west, east)
            s_east, s_north = rng.uniform(0.15, 0.35), rng.uniform(0.15, 0.35)
            east_, north_ = velocity(w, lat, lon)
            shift = odd.get(name, (0.0, 0.0))
            rows.append(f"{name};{lat:.4f};{lon:.4f};{east_ + shift[0] + rng.gauss(0, s_east):.2f};"
                        f"{north_ + shift[1] + rng.gauss(0, s_north):.2f};{s_east:.2f};{s_north:.2f};0;{plate}")
    rows += [f"{name};{lat};{lon};;;;;;EURASIA" for name, (lat, lon) in places.items()]
    write("plate_stations.csv", [
        "# LOKI sample data -- synthetic stations, the plates turn like those of the model ITRF2020",
        "# E05, A03 and N07 move differently. Without a velocity it is only computed.",
        "# station;latitude;longitude[deg];vE;vN;sigma E;sigma N[mm/yr];correlation;plate",
    ], rows)


def tides() -> None:
    """Three places and a synthetic ocean loading, strong at the coast and weak inland."""
    names = "M2 S2 N2 K2 K1 O1 P1 Q1 Mf Mm Ssa".split()
    potential = [0.632, 0.294, 0.121, 0.080, 0.369, 0.262, 0.122, 0.050, 0.067, 0.035, 0.031]
    places = {      # latitude, longitude, height; up / potential of semidiurnal, diurnal, long-period; phase
        "COAST": (48.40, -4.50, 60.0, (0.065, 0.012, 0.009), -75.0),
        "INLAND": (48.15, 17.11, 180.0, (0.0085, 0.0042, 0.010), -60.0),
        "NORTH": (65.00, -20.00, 90.0, (0.030, 0.007, 0.011), 80.0)}
    write("tide_points.csv", [
        "# LOKI sample data -- places for the tides of the Earth",
        "# point;latitude[deg];longitude[deg];height[m]",
    ], [f"{n};{lat:.2f};{lon:.2f};{h:.1f}" for n, (lat, lon, h, _, _) in places.items()])
    rows = []
    for name, (lat, lon, h, response, phase) in places.items():
        rows += [f"  {name}", f"$$ {name}, synthetic,  lon/lat: {lon:9.4f} {lat:9.4f} {h:8.2f}"]
        species = [0] * 4 + [1] * 4 + [2] * 3
        for part in (1.0, 0.25, 0.3):       # up, west, south
            rows.append(" " + "".join(f" {part * response[k] * a:.5f}".replace("0.", ".", 1)
                                      for k, a in zip(species, potential)))
        for turn in (0.0, 120.0, -95.0):
            angles = [(phase * (1 - 0.6 * k) + turn + 9 * (i % 4)) for i, k in enumerate(species)]
            rows.append(" " + "".join(f"{(v + 180) % 360 - 180:7.1f}" for v in angles))
    write("tide_ocean.blq", [
        "$$ LOKI sample data -- synthetic ocean loading, NOT FOR REAL PLACES",
        "$$ Real files: ocean tide loading provider of Onsala, holt.oso.chalmers.se/loading",
        "$$ COLUMN ORDER: " + " ".join(f"{n:>3}" for n in names),
        "$$ ROW ORDER: amplitudes [m] up, west, south; phases [deg] up, west, south",
    ], rows + ["$$ END TABLE"])


def sky() -> None:
    """Times around a leap second and today, places for the position of the Sun."""
    write("sky_times.csv", [
        "# LOKI sample data -- times in UTC, one in a line",
    ], ["1999-12-31 23:59:59.5", "2016-12-31 23:59:60", "2017-01-01 00:00:00", "2024-03-15 12:00:00",
        "2027-01-01 12:00:00"])
    write("sun_places.csv", [
        "# LOKI sample data -- places and times for the position of the Sun",
        "# place;lat[deg];lon[deg];h[m];local time (sky.time_zone)",
    ], [f"{place};{time}" for place in ("Bratislava;48.1500;17.1100;180", "Kosice;48.7200;21.2600;250",
                                        "Tromso;69.6500;18.9600;50", "Nairobi;-1.2900;36.8200;1700")
        for time in ("2027-03-20 10:00:00", "2027-06-21 13:00:00", "2027-12-22 09:30:00")])
    # Sights computed from the JPL ephemeris DE421 with random errors: reading 6", time 0.25 s.
    write("sun_azimuth.csv", [
        "# LOKI sample data -- azimuth of a target, true value 214.56789 deg, angles in gon",
        "# the time of the 8th sight is wrong by 10 s",
        "# local time;face;edge of the Sun;reading to the Sun;reading to the target",
    ], [
        "2027-05-15 08:29:59.9;1;left;149.7553;279.7429",
        "2027-05-15 08:31:34.9;1;right;150.8037;279.7407",
        "2027-05-15 08:33:10.3;2;left;350.4644;79.7428",
        "2027-05-15 08:34:45.0;2;right;351.5178;79.7427",
        "2027-05-15 08:36:20.1;1;left;151.1805;279.7434",
        "2027-05-15 08:37:54.6;1;right;152.2463;279.7395",
        "2027-05-15 08:39:30.1;2;left;351.8988;79.7414",
        "2027-05-15 08:41:14.8;2;right;352.9691;79.7429",
        "2027-05-15 08:42:39.8;1;left;152.6333;279.7427",
        "2027-05-15 08:44:15.3;1;right;153.7119;279.7430",
        "2027-05-15 08:45:49.9;2;left;353.3597;79.7410",
        "2027-05-15 08:47:25.1;2;right;354.4439;79.7431",
    ])
    write("sun_position.csv", [
        "# LOKI sample data -- elevations of the Sun at 48.7363 deg, 19.1462 deg, 405 m",
        "# zenith angles in gon, index error of the vertical circle 18 arcsec",
        "# local time;face;edge of the Sun;vertical reading",
    ], [
        "2027-05-15 07:59:59.9;1;lower;70.0688",
        "2027-05-15 08:01:19.9;1;upper;69.2438",
        "2027-05-15 08:02:39.8;2;lower;330.4066",
        "2027-05-15 08:04:00.1;2;upper;331.2324",
        "2027-05-15 10:30:00.0;1;lower;44.3724",
        "2027-05-15 10:31:19.5;1;upper;43.5901",
        "2027-05-15 10:32:40.0;2;lower;356.0039",
        "2027-05-15 10:34:00.1;2;upper;356.7825",
        "2027-05-15 12:44:59.6;1;lower;33.4867",
        "2027-05-15 12:46:20.2;1;upper;32.9130",
        "2027-05-15 12:47:40.4;2;lower;366.4784",
        "2027-05-15 12:49:00.0;2;upper;367.0439",
        "2027-05-15 15:30:00.2;1;lower;50.6317",
        "2027-05-15 15:31:19.9;1;upper;50.2648",
        "2027-05-15 15:32:39.8;2;lower;348.9148",
        "2027-05-15 15:34:00.3;2;upper;349.2765",
    ])


def orbits() -> None:
    """Two-line elements of the ISS (public, December 2019) and elements of typical orbits."""
    write("satellites.tle", [], [
        "ISS (ZARYA)",
        "1 25544U 98067A   19343.69339541  .00001764  00000-0  38792-4 0  9991",
        "2 25544  51.6439 211.2001 0007417  17.6667  85.6398 15.50103472202482"])
    write("orbits.csv", [
        "# LOKI sample data -- typical orbits, not real satellites",
        "# name;epoch UTC;semi-major axis[km];eccentricity;inclination;node;argument of perigee;mean anomaly[deg]",
    ], [f"{name};2027-06-21 00:00:00;{elements}" for name, elements in (
        ("NAVIGATION", "26560;0.008;55;40;30;10"),
        ("LOW_ORBIT", "6790;0.0008;51.6;120;60;0"),
        ("SUN_SYNCHRONOUS", "7078;0.0012;98.19;185;90;0"),
        ("LONG_ELLIPSE", "26554;0.72;63.4;250;270;0"),
        ("GEOSTATIONARY", "42164.17;0.0002;0.05;80;0;203"))])


GNSS_LIGHT, GNSS_TURN = 299792458.0, 7.2921151467e-5


def broadcast_satellites(rng: random.Random, name: str, day: dt.datetime, hour: int, week: int, toe: float):
    """Writes a navigation file of invented GPS and Galileo satellites with circular orbits.

    Returns their elements with the clock in the last place, and a function of name and time for the position.
    """
    gm = {"G": 3.986005e14, "E": 3.986004418e14}
    satellites = {}
    for system, sqrt_a, planes, per_plane in (("G", 5153.7, 6, 4), ("E", 5440.6, 3, 8)):
        for i in range(planes * per_plane):
            p, k = divmod(i, per_plane)
            satellites[f"{system}{i + 1:02d}"] = (
                sqrt_a, 0.96, round(2 * math.pi * p / planes - 2.0 + (0.5 if system == "E" else 0.0), 9),
                round(2 * math.pi * (k / per_plane + p / planes / per_plane), 9), round(rng.uniform(-2e-4, 2e-4), 12))

    def position(name, sow):
        sqrt_a, incl, node0, m0, _ = satellites[name]
        a = sqrt_a ** 2
        u = m0 + math.sqrt(gm[name[0]] / a ** 3) * (sow - toe)
        node = node0 - GNSS_TURN * (sow - toe) - GNSS_TURN * toe
        x, y = a * math.cos(u), a * math.sin(u)
        return (x * math.cos(node) - y * math.cos(incl) * math.sin(node),
                x * math.sin(node) + y * math.cos(incl) * math.cos(node), y * math.sin(incl))

    nav = []
    for sat, (sqrt_a, incl, node0, m0, clock) in satellites.items():
        number = lambda v: f"{v:19.12E}"
        nav.append(f"{sat} {day:%Y %m %d} {hour:02d} 00 00" + number(clock) + number(0) + number(0))
        for line in ((1, 0, 0, m0), (0, 0, 0, sqrt_a), (toe, 0, node0, 0), (incl, 0, 0, 0),
                     (0, 517 if sat[0] == "E" else 1, week, 0), (2, 0, 0, 0 if sat[0] == "E" else 1), (toe - 3600, 0)):
            nav.append("    " + "".join(number(v) for v in line))
    write(name, [
        f"{'     3.04           N: GNSS NAV DATA    M: MIXED':<60}RINEX VERSION / TYPE",
        f"{'LOKI sample data, invented satellites':<60}COMMENT", f"{'':<60}END OF HEADER"], nav)
    return satellites, position


def seen_from(satellites, position, name: str, sow: float, station, lat: float, lon: float):
    """Distance with the travel time, elevation and azimuth [rad] of a satellite."""
    travel = 0.075
    for _ in range(3):
        x, y, z = position(name, sow - travel)
        angle = GNSS_TURN * travel
        x, y = x * math.cos(angle) + y * math.sin(angle), -x * math.sin(angle) + y * math.cos(angle)
        d = [x - station[0], y - station[1], z - station[2]]
        travel = math.hypot(*d) / GNSS_LIGHT
    e = -math.sin(lon) * d[0] + math.cos(lon) * d[1]
    n = (-math.sin(lat) * math.cos(lon) * d[0] - math.sin(lat) * math.sin(lon) * d[1]
         + math.cos(lat) * d[2])
    u = (math.cos(lat) * math.cos(lon) * d[0] + math.cos(lat) * math.sin(lon) * d[1]
         + math.sin(lat) * d[2])
    return math.hypot(*d), math.atan2(u, math.hypot(e, n)), math.atan2(e, n) % (2 * math.pi)


def gnss_observations(rng: random.Random) -> None:
    """RINEX files of an invented station and invented satellites, with several faults.

    5 epochs are missing, E04 is never recorded, the phase of G10 slips, the codes jump
    by 1 ms against the phases and there is strong multipath in the west.
    """
    light = GNSS_LIGHT
    f1, f2 = 1575.42e6, {"G": 1227.60e6, "E": 1176.45e6}
    codes = {"G": ("C1C", "L1C", "S1C", "C2W", "L2W", "S2W"), "E": ("C1C", "L1C", "S1C", "C5Q", "L5Q", "S5Q")}
    week, sow0, toe, step, n_epochs = 2303, 432000.0, 435600.0, 60, 100     # 2024-03-01 00:00 GPS time
    epoch0 = dt.datetime(2024, 3, 1)
    lat, lon = math.radians(48.7), math.radians(19.1)
    station = geod2ecef(48.7, 19.1, 400.0)
    satellites, position = broadcast_satellites(rng, "gnss_demo_nav.rnx", epoch0, 1, week, toe)

    def label(content, name):
        return f"{content:<60}{name}"

    # -- Observations
    ambiguity = {name: (rng.randrange(-10 ** 6, 10 ** 6), rng.randrange(-10 ** 6, 10 ** 6)) for name in satellites}
    rows = []
    for k in range(n_epochs):
        if 40 <= k < 45:
            continue
        sow = sow0 + k * step
        clock = 1.5e-5 + 2e-9 * k * step
        lines = []
        for name in satellites:
            system = name[0]
            distance, elevation, azimuth = seen_from(satellites, position, name, sow, station, lat, lon)
            if elevation < math.radians(7) or name == "E04":
                continue
            low = 1 / math.sin(elevation)
            rho = distance + (clock - satellites[name][4]) * light + 2.4 * low
            jump = 0.001 * light if k >= 70 else 0.0
            noise = 0.15 * low ** 0.5
            wave = 1.5 if math.radians(240) < azimuth < math.radians(300) else 0.1
            line = name
            for band, (f, strength) in enumerate(((f1, 52), (f2[system], 48))):
                iono = 2.0 * min(low, 3.0) * (f1 / f) ** 2
                code = rho + jump + iono + rng.gauss(0, noise) + wave * math.sin(2 * math.pi * k * step / (700 + 90 * band))
                phase = (rho - iono + rng.gauss(0, 0.002)) * f / light + ambiguity[name][band]
                if name == "G10" and k >= 55:
                    phase += (3, 1)[band]
                line += f"{code:14.3f}  {phase:14.3f}  {strength - 8 * (low - 1) ** 0.5 + rng.gauss(0, 0.5):14.3f}  "
            lines.append(line.rstrip())
        when = epoch0 + dt.timedelta(seconds=k * step)
        rows.append(f"> {when:%Y %m %d %H %M} {when.second:10.7f}  0{len(lines):3d}")
        rows += lines
    write("gnss_demo.rnx", [
        label("     3.04           OBSERVATION DATA    M: MIXED", "RINEX VERSION / TYPE"),
        label("LOKI sample data, invented station", "COMMENT"), label("DEMO", "MARKER NAME"),
        label(f"{'1':<20}{'INVENTED RECEIVER':<20}{'1':<20}", "REC # / TYPE / VERS"),
        label(f"{'1':<20}{'INVENTED ANTENNA':<20}", "ANT # / TYPE"),
        label("".join(f"{v:14.4f}" for v in station), "APPROX POSITION XYZ"),
        label("".join(f"{v:14.4f}" for v in (0, 0, 0)), "ANTENNA: DELTA H/E/N"),
        *(label(f"{s}  {len(c):3d} " + " ".join(c), "SYS / # / OBS TYPES") for s, c in codes.items()),
        label(f"{step:10.3f}", "INTERVAL"),
        label("  2024    03    01    00    00    0.0000000     GPS", "TIME OF FIRST OBS"),
        label("", "END OF HEADER")], rows)


def gnss_ionosphere(rng: random.Random) -> None:
    """Six hours of an invented station under an ionosphere that is known exactly.

    Vertical TEC on the layer is vtec(); the receiver delays C1C against C2W by 5 ns and C1C
    against C5Q by -3 ns. The phase of G17 on L2 slips at 11:00, the TEC on signals of E12 waves from 10:00 to
    10:30. gnss_iono.inx has the same ionosphere, gnss_iono.bia the biases of the satellites.
    gnss_iono_*.rnx are four more stations around it for maps, every 3 minutes. The level of TEC of E12 from the
    station VYCH is wrong by 20 TECU.
    """
    light, f1, f2 = GNSS_LIGHT, 1575.42e6, {"G": 1227.60e6, "E": 1176.45e6}
    codes = {"G": ("C1C", "L1C", "C2W", "L2W"), "E": ("C1C", "L1C", "C5Q", "L5Q")}
    week, day, sow0, hours = 2303, dt.datetime(2024, 3, 1), 432000.0 + 8 * 3600, 6
    satellites, position = broadcast_satellites(rng, "gnss_iono_nav.rnx", day, 11, week, 432000.0 + 11 * 3600)
    biases = {name: (round(rng.uniform(-8, 8), 4), round(rng.uniform(-8, 8), 4)) for name in satellites}
    ambiguity = {name: (rng.randrange(-10 ** 6, 10 ** 6), rng.randrange(-10 ** 6, 10 ** 6)) for name in satellites}

    def vtec(lat_deg, lon_deg, hour):
        """TECU; moves with the Sun, highest at 14 h of local time, more electrons in the south."""
        sun = math.cos(2 * math.pi * (hour + lon_deg / 15 - 14) / 24)
        return 22 + 12 * sun - 0.15 * (lat_deg - 48)

    label = lambda content, name: f"{content:<60}{name}"

    def observe(rng, file, marker, lat_deg, lon_deg, height, receiver, step):
        lat, lon = math.radians(lat_deg), math.radians(lon_deg)
        station = geod2ecef(lat_deg, lon_deg, height)
        geocentric = math.atan2(station[2], math.hypot(station[0], station[1]))
        rows = []
        for k in range(hours * 3600 // step):
            sow = sow0 + k * step
            hour = 8 + k * step / 3600
            clock = -2e-5 + 1e-9 * k * step
            lines = []
            for name in satellites:
                system = name[0]
                distance, elevation, azimuth = seen_from(satellites, position, name, sow, station, lat, lon)
                if elevation < math.radians(8):
                    continue
                zenith = math.pi / 2 - elevation
                angle = zenith - math.asin(6371 / 6821 * math.sin(zenith))
                pierce_lat = math.asin(math.sin(geocentric) * math.cos(angle)
                                       + math.cos(geocentric) * math.sin(angle) * math.cos(azimuth))
                pierce_lon = lon + math.asin(math.sin(angle) * math.sin(azimuth) / math.cos(pierce_lat))
                tec = vtec(math.degrees(pierce_lat), math.degrees(pierce_lon), hour)
                if marker == "DEMO" and name == "E12" and 10 <= hour < 10.5:
                    tec += 2.0 * math.sin(2 * math.pi * k * step / 240)
                if marker == "VYCH" and name == "E12":
                    tec += 20.0
                tec /= math.sqrt(1 - (6371 / (6371 + 506.7) * math.sin(0.9782 * zenith)) ** 2)
                low = 1 / math.sin(elevation)
                rho = distance + (clock - satellites[name][4]) * light + 2.4 * low
                line = name
                for band, f in enumerate((f1, f2[system])):
                    iono = 40.308e16 / f ** 2 * tec
                    bias = (biases[name][band] + (receiver[system] if band == 0 else 0.0)) * 1e-9 * light
                    code = rho + iono + bias + rng.gauss(0, 0.15 * low ** 0.5)
                    phase = (rho - iono + rng.gauss(0, 0.001)) * f / light + ambiguity[name][band]
                    if marker == "DEMO" and name == "G17" and band == 1 and hour >= 11:
                        phase += 7
                    line += f"{code:14.3f}  {phase:14.3f}  "
                lines.append(line.rstrip())
            when = day + dt.timedelta(hours=8, seconds=k * step)
            rows.append(f"> {when:%Y %m %d %H %M} {when.second:10.7f}  0{len(lines):3d}")
            rows += lines
        write(file, [
            label("     3.04           OBSERVATION DATA    M: MIXED", "RINEX VERSION / TYPE"),
            label("LOKI sample data, invented station", "COMMENT"), label(marker, "MARKER NAME"),
            label(f"{'1':<20}{'INVENTED RECEIVER':<20}{'1':<20}", "REC # / TYPE / VERS"),
            label(f"{'1':<20}{'INVENTED ANTENNA':<20}", "ANT # / TYPE"),
            label("".join(f"{v:14.4f}" for v in station), "APPROX POSITION XYZ"),
            label("".join(f"{v:14.4f}" for v in (0, 0, 0)), "ANTENNA: DELTA H/E/N"),
            *(label(f"{s}  {len(c):3d} " + " ".join(c), "SYS / # / OBS TYPES") for s, c in codes.items()),
            label(f"{step:10.3f}", "INTERVAL"),
            label("  2024    03    01    08    00    0.0000000     GPS", "TIME OF FIRST OBS"),
            label("", "END OF HEADER")], rows)

    delay = {"G": 5.0, "E": -3.0}
    observe(rng, "gnss_iono.rnx", "DEMO", 48.7, 19.1, 400.0, delay, 60)
    others = random.Random(SEED + 1)
    for marker, *place, gps, galileo in (("ZAPA", 50.0, 8.0, 200.0, -4.0, 2.0), ("SEVE", 55.5, 14.0, 50.0, 8.0, 1.0),
                                         ("JUHO", 43.0, 13.0, 100.0, 1.0, 6.0), ("VYCH", 49.5, 28.0, 300.0, -7.0, -2.0)):
        observe(others, f"gnss_iono_{marker.lower()}.rnx", marker, *place, {"G": gps, "E": galileo}, 180)
    write("gnss_iono.bia", ["%=BIA 1.00 LOK 2024:061:00000 LOK 2024:061:00000 2024:062:00000 A 00000000", "+BIAS/SOLUTION",
          "*BIAS SVN_ PRN STATION__ OBS1 OBS2 BIAS_START____ BIAS_END______ UNIT __ESTIMATED_VALUE____ _STD_DEV___"],
          [f" OSB  {name[0]}0{name[1:]} {name}           {code}       2024:061:00000 2024:062:00000 ns   {value:21.4f} {0:11.4f}"
           for name, pair in biases.items() for code, value in zip(codes[name[0]][0::2], pair)]
          + ["-BIAS/SOLUTION", "%=ENDBIA"])
    maps = []
    lats, lons = [87.5 - 5 * i for i in range(36)], [-180 + 10 * i for i in range(37)]
    for m in range(hours + 1):
        maps += [label(f"{m + 1:6d}", "START OF TEC MAP"),
                 label("".join(f"{v:6d}" for v in (2024, 3, 1, 8 + m, 0, 0)), "EPOCH OF CURRENT MAP")]
        for la in lats:
            maps.append(label(f"  {la:6.1f}{-180:6.1f}{180:6.1f}{10:6.1f}{450:6.1f}", "LAT/LON1/LON2/DLON/H"))
            values = [round(10 * vtec(la, lo, 8 + m)) for lo in lons]
            maps += ["".join(f"{v:5d}" for v in values[i:i + 16]) for i in range(0, len(values), 16)]
        maps.append(label(f"{m + 1:6d}", "END OF TEC MAP"))
    write("gnss_iono.inx", [
        label("     1.0            IONOSPHERE MAPS     GNSS", "IONEX VERSION / TYPE"),
        label("LOKI sample data, invented ionosphere", "COMMENT"),
        label("".join(f"{v:6d}" for v in (2024, 3, 1, 8, 0, 0)), "EPOCH OF FIRST MAP"),
        label("".join(f"{v:6d}" for v in (2024, 3, 1, 14, 0, 0)), "EPOCH OF LAST MAP"),
        label(f"{3600:6d}", "INTERVAL"), label(f"{hours + 1:6d}", "# OF MAPS IN FILE"), label("  NONE", "MAPPING FUNCTION"),
        label(f"{6371:8.1f}", "BASE RADIUS"), label(f"{2:6d}", "MAP DIMENSION"),
        label(f"  {450:6.1f}{450:6.1f}{0:6.1f}", "HGT1 / HGT2 / DHGT"), label(f"  {87.5:6.1f}{-87.5:6.1f}{-5:6.1f}", "LAT1 / LAT2 / DLAT"),
        label(f"  {-180:6.1f}{180:6.1f}{10:6.1f}", "LON1 / LON2 / DLON"), label(f"{-1:6d}", "EXPONENT"),
        label("DIFFERENTIAL CODE BIASES", "START OF AUX DATA"),
        *(label(f"   {s}  DEMO                {delay[s]:10.3f}{0.1:10.3f}", "STATION / BIAS / RMS") for s in "GE"),
        label("DIFFERENTIAL CODE BIASES", "END OF AUX DATA"), label("", "END OF HEADER")],
        maps + [label("", "END OF FILE")])


def gnss_products(rng: random.Random) -> None:
    """SP3, CLK and NAV files of 16 invented GLONASS satellites for 12 hours, with several faults.

    SP3: R05 is 0.5 m off at 04:00, R09 is missing from 06:00 to 07:15. CLK: the clock of R12 jumps
    by 8 ns at 08:00, R03 is missing for an hour. NAV: one message of R14 is 40 m off.
    """
    gm, radius, j2, rate = 3.986004415e14, 6378136.3, 1.0826355e-3, 7.292115e-5
    c22, s22 = 1.5745e-6, -9.0387e-7
    c30, c31, s31, c32, s32, c33, s33 = 2.5324e-6, 2.1924e-6, 2.680e-7, 3.090e-7, -2.114e-7, 1.006e-7, 1.972e-7
    pole = math.radians(0.0056 / 3600), math.radians(0.2699 / 3600)             # IERS, 2024-03-01
    start, step, n_epochs = dt.datetime(2024, 3, 1), 900, 49
    day0 = (start - dt.datetime(2000, 1, 1, 12)).total_seconds() / 86400
    leap = 18                                                                   # GPS - UTC

    def sidereal(t):                                                            # t = GPS seconds from the start
        days = day0 + (t - leap) / 86400
        return math.radians((280.46061837 + 360.98564736629 * days) % 360)

    def axis_shift(t):
        """Angles of precession and nutation since the start, so that the integration has a fixed system."""
        def angles(days):
            node, sun, moon = (math.radians(a + b * days) for a, b in (
                (125.045, -0.0529538), (280.466, 0.98564736), (218.317, 13.17639648)))
            psi = -17.20 * math.sin(node) - 1.32 * math.sin(2 * sun) - 0.23 * math.sin(2 * moon)
            eps = 9.20 * math.cos(node) + 0.57 * math.cos(2 * sun) + 0.10 * math.cos(2 * moon)
            return [math.radians(a / 3600) for a in (46.12 * days / 365.25, 0.3978 * psi + 20.042 * days / 365.25, eps)]
        return [b - a for a, b in zip(angles(day0), angles(day0 + t / 86400))]

    def sun_moon(t):
        """Vectors [m] in the system of the equator of date, 0.01 deg and 0.1 deg."""
        days = day0 + t / 86400
        sine, cosine = (lambda x: math.sin(math.radians(x))), (lambda x: math.cos(math.radians(x)))
        tilt = 23.439 - 4e-7 * days
        g = 357.529 + 0.98560028 * days
        sun = (280.459 + 0.98564736 * days + 1.915 * sine(g) + 0.020 * sine(2 * g), 0.0,
               1.495978707e11 * (1.00014 - 0.01671 * cosine(g) - 0.00014 * cosine(2 * g)))
        l, m, d, f = (218.316 + 13.17639648 * days, 134.963 + 13.06499295 * days,
                      297.850 + 12.19074912 * days, 93.272 + 13.22935024 * days)
        moon = (l + 6.289 * sine(m) + 1.274 * sine(2 * d - m) + 0.658 * sine(2 * d) + 0.214 * sine(2 * m)
                - 0.186 * sine(g) - 0.114 * sine(2 * f), 5.128 * sine(f) + 0.281 * sine(m + f) + 0.278 * sine(m - f),
                1000 * (385001 - 20905 * cosine(m) - 3699 * cosine(2 * d - m) - 2956 * cosine(2 * d)))
        out = []
        for lon, lat, r in (sun, moon):
            x, y, z = r * cosine(lat) * cosine(lon), r * cosine(lat) * sine(lon), r * sine(lat)
            out.append(of_date((x, y * cosine(tilt) - z * sine(tilt), y * sine(tilt) + z * cosine(tilt)), t, -1))
        return out

    def of_date(v, t, sign=1):
        """From the system of the integration to the equator of date, or back with sign -1."""
        m, n, e = (sign * a for a in axis_shift(t))
        return v[0] - m * v[1] - n * v[2], v[1] + m * v[0] - e * v[2], v[2] + n * v[0] + e * v[1]

    def turn(v, angle):
        return (v[0] * math.cos(angle) + v[1] * math.sin(angle), -v[0] * math.sin(angle) + v[1] * math.cos(angle), v[2])

    def fixed(v, t):
        """From the system of the integration to the one fixed to the Earth."""
        x, y, z = turn(of_date(v, t), sidereal(t))
        return x + pole[0] * z, y - pole[1] * z, z - pole[0] * x + pole[1] * y

    def outer(t, p):
        """Attraction of the Sun and the Moon against the one of the Earth."""
        out = [0.0, 0.0, 0.0]
        for body, mass in zip(sun_moon(t), (1.32712440018e20, 4.9028e12)):
            d = [b - x for b, x in zip(body, p)]
            a, b = mass / math.hypot(*d) ** 3, mass / math.hypot(*body) ** 3
            out = [o + a * u - b * v for o, u, v in zip(out, d, body)]
        return out

    def acceleration(t, position):
        p = of_date(position, t)
        r = math.hypot(*p)
        k, z2 = 1.5 * j2 * (radius / r) ** 2, 5 * (p[2] / r) ** 2
        central = -gm / r ** 3
        a = [central * p[0] * (1 + k * (1 - z2)), central * p[1] * (1 + k * (1 - z2)), central * p[2] * (1 + k * (3 - z2))]
        angle = sidereal(t)
        x, y, z = turn(p, angle)
        # Potential 3 gm R^2 (c22 (x^2 - y^2) + 2 s22 x y) / r^5
        q, w = 3 * gm * radius ** 2 / r ** 5, c22 * (x * x - y * y) + 2 * s22 * x * y
        tesseral = turn((q * (2 * c22 * x + 2 * s22 * y - 5 * w * x / r ** 2),
                         q * (-2 * c22 * y + 2 * s22 * x - 5 * w * y / r ** 2), q * (-5 * w * z / r ** 2)), -angle)
        # Potential gm R^3 h / r^7, h = polynomial of degree 3
        band, wide = 1.5 * (5 * z * z - r * r), c32 * (x * x - y * y) + 2 * s32 * x * y
        h = (c30 * z * (5 * z * z - 3 * r * r) / 2 + (c31 * x + s31 * y) * band + 15 * z * wide
             + 15 * (c33 * (x ** 3 - 3 * x * y * y) + s33 * (3 * x * x * y - y ** 3)))
        side, k3 = c31 * x + s31 * y, gm * radius ** 3 / r ** 7
        slope = (-3 * c30 * z * x + c31 * band - 3 * x * side + 30 * z * (c32 * x + s32 * y)
                 + 45 * (c33 * (x * x - y * y) + 2 * s33 * x * y),
                 -3 * c30 * z * y + s31 * band - 3 * y * side + 30 * z * (s32 * x - c32 * y)
                 + 45 * (s33 * (x * x - y * y) - 2 * c33 * x * y),
                 c30 * (4.5 * z * z - 1.5 * r * r) + 12 * z * side + 15 * wide)
        third = turn([k3 * (g - 7 * h * u / r ** 2) for g, u in zip(slope, (x, y, z))], -angle)
        earth = of_date([u + v + w for u, v, w in zip(a, tesseral, third)], t, -1)
        return [a + o for a, o in zip(earth, outer(t, position))]

    def advance(t, p, v, h):
        """One step of Runge and Kutta."""
        mix = lambda a, b, k: [x + k * y for x, y in zip(a, b)]
        a1 = acceleration(t, p)
        v2, a2 = mix(v, a1, h / 2), acceleration(t + h / 2, mix(p, v, h / 2))
        v3, a3 = mix(v, a2, h / 2), acceleration(t + h / 2, mix(p, v2, h / 2))
        v4, a4 = mix(v, a3, h), acceleration(t + h, mix(p, v3, h))
        return ([x + h / 6 * (a + 2 * b + 2 * c + d) for x, a, b, c, d in zip(p, v, v2, v3, v4)],
                [x + h / 6 * (a + 2 * b + 2 * c + d) for x, a, b, c, d in zip(v, a1, a2, a3, a4)])

    names = [f"R{k:02d}" for k in range(1, 17)]
    positions, states = {}, {}
    for i, name in enumerate(names):
        node, along, incl = math.radians(120 * (i // 8) + 40), math.radians(45 * (i % 8) + 15 * (i // 8)), math.radians(64.8)
        r, speed = 25508000.0, math.sqrt(gm / 25508000.0)
        axis = (math.cos(node), math.sin(node), 0.0)
        side = (-math.cos(incl) * math.sin(node), math.cos(incl) * math.cos(node), math.sin(incl))
        p = [r * (math.cos(along) * a + math.sin(along) * b) for a, b in zip(axis, side)]
        v = [speed * (-math.sin(along) * a + math.cos(along) * b) for a, b in zip(axis, side)]
        # The messages have a whole second of UTC, so the integration starts at 23:44:42 UTC.
        t, h = -900 + leap, 30.0
        while t <= (n_epochs - 1) * step + 900:
            if (t - leap) % 900 == 0:
                states[name, int(t - leap)] = (p, v)
            # The epochs of SP3 lie 12 s after a step.
            if (t + 12) % step == 0:
                positions[name, int(t + 12)] = fixed(advance(t, p, v, 12.0)[0], t + 12)
            p, v = advance(t, p, v, h)
            t += h
    clocks = {name: (rng.uniform(-1e-4, 1e-4), rng.uniform(-2e-12, 2e-12)) for name in names}

    def clock(name, t):
        return clocks[name][0] + clocks[name][1] * t

    # -- SP3
    gps = start - dt.datetime(1980, 1, 6)
    rows = []
    for k in range(n_epochs):
        t = k * step
        when = start + dt.timedelta(seconds=t)
        rows.append(f"*  {when:%Y} {when.month:2d} {when.day:2d} {when.hour:2d} {when.minute:2d}  0.00000000")
        for name in names:
            if name == "R09" and 24 <= k <= 29:
                continue
            x = [round(c / 1000 + rng.gauss(0, 5e-6), 6) for c in positions[name, t]]
            if name == "R05" and k == 16:
                x[0] += 0.0005
            rows.append(f"P{name}" + "".join(f"{c:14.6f}" for c in x) + f"{clock(name, t) * 1e6:14.6f}")
    write("gnss_demo.sp3", [
        f"#dP{start:%Y} {start.month:2d} {start.day:2d}  0  0  0.00000000 {n_epochs:7d} ORBIT IGS20 FIT LOKI",
        f"## {gps.days // 7:4d} {gps.days % 7 * 86400 + gps.seconds:15.8f} {step:14.8f} "
        f"{(start - dt.datetime(1858, 11, 17)).days:5d} 0.0000000000000",
        f"+   {len(names):2d}   " + "".join(names) + "  0",
        "%c R  cc GPS ccc cccc cccc cccc cccc ccccc ccccc ccccc ccccc",
        "/* LOKI sample data, invented satellites"], rows + ["EOF"])

    # -- CLK
    rows = []
    wander = dict.fromkeys(names, 0.0)
    for k in range(0, (n_epochs - 1) * step // 300 + 1):
        t = k * 300
        when = start + dt.timedelta(seconds=t)
        for name in names:
            wander[name] += rng.gauss(0, 2e-11)
            if name == "R03" and 60 <= k < 72:
                continue
            bias = clock(name, t) + wander[name] + (8e-9 if name == "R12" and k >= 96 else 0.0)
            rows.append(f"AS {name:<9} {when:%Y %m %d %H %M} {0:9.6f}  1   {bias:19.12E}")
    label = lambda content, name: f"{content:<60}{name}"
    write("gnss_demo.clk", [
        label("     3.00           C                   R", "RINEX VERSION / TYPE"),
        label("LOKI sample data, invented satellites", "COMMENT"), label("", "END OF HEADER")], rows)

    # -- NAV: a position, velocity and the attraction of the Sun and the Moon every half an hour
    rows = []
    for m in range(-1, 2 * (n_epochs - 1) * step // 3600 + 1):
        utc = m * 1800 + 900
        if (names[0], utc) not in states:
            continue
        when = start + dt.timedelta(seconds=utc)
        for name in names:
            t = utc + leap
            p, v = states[name, utc]
            x, w, a = fixed(p, t), fixed(v, t), fixed(outer(t, p), t)
            w = (w[0] + rate * x[1], w[1] - rate * x[0], w[2])
            x = [c + rng.gauss(0, 0.4) for c in x]
            if name == "R14" and m == 11:
                x[2] += 40.0
            number = lambda value: f"{value:19.12E}"
            rows.append(f"{name} {when:%Y %m %d %H %M %S}" + number(clock(name, t) + rng.gauss(0, 2e-9))
                        + number(clocks[name][1]) + number(utc % 86400))
            for axis, last in enumerate((0, 1, 0)):
                rows.append("    " + "".join(number(c) for c in (x[axis] / 1000, w[axis] / 1000, a[axis] / 1000, last)))
    write("gnss_demo_glonass.rnx", [
        label("     3.04           N: GNSS NAV DATA    R: GLONASS", "RINEX VERSION / TYPE"),
        label("LOKI sample data, invented satellites", "COMMENT"), label("", "END OF HEADER")], rows)


def gnss_troposphere(rng: random.Random) -> None:
    """Six hours of an invented station under 24 invented satellites and its weather.

    The pressure falls from 965 to 962 hPa, the wet delay grows from 100 to 160 mm between 04:00 and
    05:00 GPS time, and there is 1 mm more delay to the north and 0.5 mm less to the east.
    The official solution (gnss_tropo.tro) is the truth with an error of 2 mm.
    """
    light, turn, gm = 299792458.0, 7.2921151467e-5, 3.986004418e14
    f1, f2 = 1575.42e6, 1227.60e6
    first, hours, step = 2 * 3600, 6, 120                                       # observations 02:00 - 08:00
    epoch0, doy = dt.datetime(2024, 3, 1), 61                                   # GPS time
    lat, lon, height = math.radians(45.0), math.radians(15.0), 400.0
    station = geod2ecef(45.0, 15.0, height)
    radius, incl = 26560e3, math.radians(55)
    satellites = {f"G{i + 1:02d}": (2 * math.pi * (i // 4) / 6, 2 * math.pi * (i % 4 / 4 + i // 4 / 24),
                                    round(rng.uniform(-2e-4, 2e-4), 12)) for i in range(24)}
    rate = math.sqrt(gm / radius ** 3)

    def position(name, t):
        node, u = satellites[name][0] - turn * t, satellites[name][1] + rate * t
        x, y = radius * math.cos(u), radius * math.sin(u)
        return (x * math.cos(node) - y * math.cos(incl) * math.sin(node),
                x * math.sin(node) + y * math.cos(incl) * math.cos(node), y * math.sin(incl))

    def pressure(t):
        return 965.0 - 0.5 * t / 3600

    def hydrostatic(t):
        return 0.0022768 * pressure(t) / (1.0 - 0.00266 * math.cos(2 * lat) - 2.8e-7 * height)

    def wet(t):
        return 0.100 + 0.060 * min(max(t / 3600 - 4, 0), 1)

    # -- Mapping functions of Niell 1996 at the latitude of 45 degrees
    def mapping(a, b, c, s):
        return (1 + a / (1 + b / (1 + c))) / (s + a / (s + b / (s + c)))

    season = math.cos(2 * math.pi * (doy - 28) / 365.25)
    dry = [v - season * w for v, w in ((1.2465397e-3, 2.6523662e-5), (2.9288445e-3, 3.0515550e-5),
                                       (63.721774e-3, 4.3497037e-5))]

    def troposphere(t, elevation, azimuth):
        s = math.sin(elevation)
        mh = mapping(*dry, s) + height / 1000 * (1 / s - mapping(2.53e-5, 5.49e-3, 1.14e-3, s))
        mg = 1 / (s * math.tan(elevation) + 0.0032)
        return (hydrostatic(t) * mh + wet(t) * mapping(5.8118019e-4, 1.4572752e-3, 4.3908931e-2, s)
                + mg * (0.0010 * math.cos(azimuth) - 0.0005 * math.sin(azimuth)))

    # -- Precise orbits and clocks 00:00 - 10:00
    rows = []
    for k in range(41):
        when = epoch0 + dt.timedelta(minutes=15 * k)
        rows.append(f"*  {when:%Y} {when.month:2d} {when.day:2d} {when.hour:2d} {when.minute:2d}  0.00000000")
        rows += [f"P{name}" + "".join(f"{c / 1000:14.6f}" for c in position(name, 900.0 * k))
                 + f"{satellites[name][2] * 1e6:14.6f}" for name in satellites]
    write("gnss_tropo.sp3", [
        "#dP2024  3  1  0  0  0.00000000      41 ORBIT IGS20 FIT LOKI",
        "## 2303 432000.00000000   900.00000000 60370 0.0000000000000",
        "+   24   " + "".join(list(satellites)[:17]), "+        " + "".join(list(satellites)[17:]) + "  0" * 10,
        "%c G  cc GPS ccc cccc cccc cccc cccc ccccc ccccc ccccc ccccc",
        "/* LOKI sample data, invented satellites"], rows + ["EOF"])
    label = lambda content, name: f"{content:<60}{name}"
    write("gnss_tropo.clk", [
        label("     3.00           C                   G", "RINEX VERSION / TYPE"),
        label("LOKI sample data, invented satellites", "COMMENT"), label("", "END OF HEADER")],
        [f"AS {name:<9} {epoch0 + dt.timedelta(minutes=10 * k):%Y %m %d %H %M} {0:9.6f}  1   {satellites[name][2]:19.12E}"
         for k in range(61) for name in satellites])

    # -- Observations
    ambiguity = {name: (rng.randrange(-10 ** 6, 10 ** 6), rng.randrange(-10 ** 6, 10 ** 6)) for name in satellites}
    rows = []
    for k in range(hours * 3600 // step):
        t = first + k * step                                                    # by the clock of the receiver
        clock = 1.5e-5
        lines = []
        for name in satellites:
            travel = 0.075
            for _ in range(4):
                x, y, z = position(name, t - clock - travel)
                angle = turn * travel
                d = [x * math.cos(angle) + y * math.sin(angle) - station[0],
                     -x * math.sin(angle) + y * math.cos(angle) - station[1], z - station[2]]
                travel = math.hypot(*d) / light
            e = -math.sin(lon) * d[0] + math.cos(lon) * d[1]
            n = -math.sin(lat) * (math.cos(lon) * d[0] + math.sin(lon) * d[1]) + math.cos(lat) * d[2]
            u = math.cos(lat) * (math.cos(lon) * d[0] + math.sin(lon) * d[1]) + math.sin(lat) * d[2]
            elevation, azimuth = math.atan2(u, math.hypot(e, n)), math.atan2(e, n)
            if elevation < math.radians(4):
                continue
            low = 1 / math.sin(elevation)
            rho = math.hypot(*d) + (clock - satellites[name][2]) * light + troposphere(t, elevation, azimuth)
            line = name
            for band, f in enumerate((f1, f2)):
                iono = 2.0 * min(low, 3.0) * (f1 / f) ** 2
                code = rho + iono + rng.gauss(0, 0.15 * low ** 0.5)
                phase = (rho - iono + rng.gauss(0, 0.001 * low ** 0.5)) * f / light + ambiguity[name][band]
                line += f"{code:14.3f}  {phase:14.3f}  "
            lines.append(line.rstrip())
        when = epoch0 + dt.timedelta(seconds=t)
        rows.append(f"> {when:%Y %m %d %H %M} {when.second:10.7f}  0{len(lines):3d}")
        rows += lines
    write("gnss_tropo.rnx", [
        label("     3.04           OBSERVATION DATA    G: GPS", "RINEX VERSION / TYPE"),
        label("LOKI sample data, invented station", "COMMENT"), label("DEMO", "MARKER NAME"),
        label(f"{'1':<20}{'INVENTED RECEIVER':<20}{'1':<20}", "REC # / TYPE / VERS"),
        label(f"{'1':<20}{'INVENTED ANTENNA':<20}", "ANT # / TYPE"),
        # The header knows the position only to several metres.
        label("".join(f"{v + s:14.4f}" for v, s in zip(station, (4, -3, 5))), "APPROX POSITION XYZ"),
        label("".join(f"{v:14.4f}" for v in (0, 0, 0)), "ANTENNA: DELTA H/E/N"),
        label("G    4 C1C L1C C2W L2W", "SYS / # / OBS TYPES"), label(f"{step:10.3f}", "INTERVAL"),
        label("  2024    03    01    02    00    0.0000000     GPS", "TIME OF FIRST OBS"),
        label("", "END OF HEADER")], rows)

    # -- Weather: a barometer 10 m under the antenna, times in UTC
    rows = []
    for k in range(-1, 11):
        t = k * 3600 + GPS_UTC_LEAP_S
        kelvin = 273.15 + 8 + 0.5 * k
        below = pressure(t) * (1 - 0.0065 * 10 / kelvin) ** -5.2558
        rows.append(f"{epoch0 + dt.timedelta(hours=k):%Y-%m-%d %H:%M};{below:.2f};{kelvin - 273.15:.1f}")
    write("gnss_tropo_weather.csv", ["time;pressure_hpa;temperature_c"], rows)

    # -- Levels of a weather model like the file of ERA5 from Copernicus; the geoid is 45 m over the ellipsoid
    base, g0, gas = height - 45.0, 9.80665, 287.058
    rows = []
    for k in (0, 6, 12):
        t = k * 3600 + GPS_UTC_LEAP_S
        warm = 282.0 + 0.3 * k                                                  # at the station [K]

        def state(h, e0):
            kelvin = warm - 0.0065 * (min(h, 11000.0) - base)
            p = pressure(t) * (kelvin / warm) ** (g0 / (gas * 0.0065))
            if h > 11000.0:
                p *= math.exp(-g0 * (h - 11000.0) / (gas * kelvin))
            return p, kelvin, e0 * (p / pressure(t)) ** 4

        # Humidity at the station that gives the wet delay of the sample
        parts = (state(base + 10 * i + 5, 1.0) for i in range(2000))
        e0 = wet(t) / (1e-6 * 10 * sum(22.1 * e / kelvin + 3.776e5 * e / kelvin ** 2 for _, kelvin, e in parts))
        for level in (1000, 925, 850, 700, 600, 500, 400, 300, 250, 200, 150, 100, 50):
            low, high = -1000.0, 40000.0
            while high - low > 1e-4:
                middle = (low + high) / 2
                low, high = (middle, high) if state(middle, e0)[0] > level else (low, middle)
            p, kelvin, e = state(low, e0)
            q = 0.622 * e / (p - 0.378 * e)
            rows.append(f"{epoch0 + dt.timedelta(hours=k):%Y-%m-%d %H:%M:%S},{level:.1f},{low * g0:.2f},{q:.6e},"
                        f"{kelvin:.3f},45.0,15.0")
    write("gnss_tropo_era5.csv", ["valid_time,pressureLevel,z,q,t,latitude,longitude"], rows)

    rows = []
    for k in range(0, 10):
        t = 1800 + 3600 * k
        # Mean of the wet delay over the hour
        mean = hydrostatic(t) + sum(wet(t + 60 * (m - 29.5)) for m in range(60)) / 60
        rows.append(f" DEMO00XXX 2024:061:{t:05d} {1000 * mean + rng.gauss(0, 2):7.1f}    2.0   1.000  0.100  -0.500  0.100")
    write("gnss_tropo.tro", [
        "%=TRO 2.00 LOK 2024:061:00000 LOK 2024:061:00000 2024:061:36000 P  MIX", "+FILE/REFERENCE",
        " DESCRIPTION        LOKI sample data, invented station", "-FILE/REFERENCE", "+TROP/DESCRIPTION",
        " TROPO PARAMETER NAMES         TROTOT STDDEV TGNTOT STDDEV TGETOT STDDEV",
        " TROPO PARAMETER UNITS          1e+03  1e+03  1e+03  1e+03  1e+03  1e+03", "-TROP/DESCRIPTION",
        "+TROP/SOLUTION", "*STATION__ _____EPOCH____ TROTOT STDDEV  TGNTOT STDDEV  TGETOT STDDEV"],
        rows + ["-TROP/SOLUTION", "%=ENDTRO"])


def grib1(parameter: int, level: int, when: dt.datetime, north: float, west: float, step: float, rows: list) -> bytes:
    """One field as GRIB edition 1 like ERA5 from Copernicus. Level 0 = the ground."""
    big = lambda v, n: int(v).to_bytes(n, "big")
    sign = lambda v, n: big(abs(v) | (1 << (8 * n - 1) if v < 0 else 0), n)
    flat = [v for row in rows for v in row]
    low, bits = min(flat), 16
    power = max(-60, math.ceil(math.log2(max(max(flat) - low, 1e-30) / (2 ** bits - 1))))
    # Reference value as a number of IBM, rounded down
    exponent = 64
    while abs(low) >= 16.0 ** (exponent - 64):
        exponent += 1
    while low and abs(low) < 16.0 ** (exponent - 65):
        exponent -= 1
    fraction = math.floor(low / 16.0 ** (exponent - 64) * 2 ** 24)
    base = fraction / 2 ** 24 * 16.0 ** (exponent - 64)
    ibm = big(exponent | (128 if fraction < 0 else 0), 1) + big(abs(fraction), 3)
    product = (big(28, 3) + bytes([128, 98, 145, 255, 128, parameter, 100 if level else 1]) + big(level, 2)
               + bytes([when.year % 100 or 100, when.month, when.day, when.hour, when.minute, 1, 0, 0, 0, 0, 0, 0,
                        (when.year - 1) // 100 + 1, 0]) + sign(0, 2))
    milli = lambda v: round(1000 * v)
    ny, nx = len(rows), len(rows[0])
    grid = (big(32, 3) + bytes([0, 255, 0]) + big(nx, 2) + big(ny, 2) + sign(milli(north), 3) + sign(milli(west), 3)
            + bytes([128]) + sign(milli(north - step * (ny - 1)), 3) + sign(milli(west + step * (nx - 1)), 3)
            + big(milli(step), 2) + big(milli(step), 2) + bytes([0]) + bytes(4))
    packed = b"".join(big(min(2 ** bits - 1, round((v - base) / 2.0 ** power)), 2) for v in flat)
    data = bytes([0]) + sign(power, 2) + ibm + bytes([bits]) + packed
    unused = (len(data) + 3) % 2                    # the section has an even length
    data = big(len(data) + 3 + unused, 3) + bytes([8 * unused]) + data[1:] + bytes(unused)
    body = product + grid + data + b"7777"
    return b"GRIB" + big(len(body) + 8, 3) + bytes([1]) + body


def gnss_combine() -> None:
    """Invented network of 16 stations and an invented weather model over an area.

    The stations have 6 mm more wet delay at the sea level than the model in the west and 14 mm more in the east.
    The height over the sea level of LOW1 is wrong by 300 m, the delay of BAD1 by 40 mm.
    """
    rng = random.Random(SEED + 1)
    north, west, step, ny, nx = 50.0, 13.0, 0.5, 7, 9
    g0, gas, day = 9.80665, 287.058, dt.datetime(2024, 3, 1)
    levels = (1000, 925, 850, 700, 600, 500, 400, 300, 250, 200, 150, 100, 50)

    def sea(lat, lon, hour):
        """Pressure, temperature and vapour pressure at the sea level."""
        return 1012 + 0.8 * (lon - 15) - 0.1 * hour, 285 - 0.8 * (lat - 48.5) + 0.1 * hour, 9 - 0.4 * (lat - 48.5) + 0.1 * hour

    def state(h, p0, t0, e0):
        """The same at a geopotential height."""
        kelvin = t0 - 0.0065 * min(h, 11000.0)
        p = p0 * (kelvin / t0) ** (g0 / (gas * 0.0065))
        if h > 11000.0:
            p *= math.exp(-g0 * (h - 11000.0) / (gas * kelvin))
        return p, kelvin, e0 * (p / p0) ** 4

    content = bytearray()
    for hour in (0, 6, 12):
        fields = {129: {}, 130: {}, 133: {}}
        for i in range(ny):
            for j in range(nx):
                air = sea(north - step * i, west + step * j, hour)
                for level in levels:
                    low, high = -1000.0, 40000.0
                    while high - low > 1e-3:
                        middle = (low + high) / 2
                        low, high = (middle, high) if state(middle, *air)[0] > level else (low, middle)
                    p, kelvin, e = state(low, *air)
                    for parameter, value in ((129, low * g0), (130, kelvin), (133, 0.622 * e / (p - 0.378 * e))):
                        fields[parameter].setdefault(level, []).append(value)
        for parameter, by_level in fields.items():
            for level, v in by_level.items():
                content += grib1(parameter, level, day + dt.timedelta(hours=hour), north, west, step,
                                 [v[nx * i:nx * (i + 1)] for i in range(ny)])
    (OUT_DIR / "gnss_combine_era5.grib").write_bytes(content)
    terrain = [[g0 * (500 + 250 * math.sin(1.5 * i) * math.cos(j)) for j in range(nx)] for i in range(ny)]
    (OUT_DIR / "gnss_combine_terrain.grib").write_bytes(grib1(129, 0, dt.datetime(2024, 1, 1), north, west, step, terrain))

    names = [f"ST{k + 1:02d}" for k in range(14)] + ["LOW1", "BAD1"]
    sites, solution = [], []
    for k, name in enumerate(names):
        lat = 47.3 + 0.8 * (k % 4) + rng.uniform(-0.15, 0.15)
        lon = 13.4 + 1.05 * (k // 4) + rng.uniform(-0.2, 0.2)
        height = round(rng.uniform(150, 900), 1)
        sites.append(f" {name}00XXX A  {10000 + k}M001 P {'Invented station, XX':<22} {lon:10.6f} {lat:10.6f} {height + 45:9.3f} "
                     f"{height - (300 if name == 'LOW1' else 0):9.3f}")
        normal = 9.780325 * (1 + 0.00193185 * math.sin(math.radians(lat)) ** 2) / math.sqrt(
            1 - 0.00669435 * math.sin(math.radians(lat)) ** 2)
        h0 = height * normal / g0                                               # geopotential height, 0.1 m is enough
        for hour in range(12):
            air = sea(lat, lon, hour + 0.5)
            p = state(h0, *air)[0]
            zhd = 0.0022768 * p / (1 - 0.00266 * math.cos(2 * math.radians(lat)) - 2.8e-7 * height)
            wet, size = 0.0, 20.0
            for m in range(600):
                _, kelvin, e = state(h0 + size * (m + 0.5), *air)
                wet += 1e-6 * size * g0 / normal * (22.1 * e / kelvin + 3.776e5 * e / kelvin ** 2)
            more = (0.010 + 0.002 * (lon - 15)) * (p / air[0]) ** 4
            ztd = zhd + wet + more + (0.040 if name == "BAD1" else 0) + rng.gauss(0, 0.001)
            solution.append(f" {name}00XXX 2024:061:{3600 * hour + 1800:05d} {1000 * ztd:7.1f}    1.0")
    write("gnss_combine.tro", [
        "%=TRO 2.00 LOK 2024:061:00000 LOK 2024:061:00000 2024:061:43200 P  MIX", "+FILE/REFERENCE",
        " DESCRIPTION        LOKI sample data, invented stations", "-FILE/REFERENCE", "+TROP/DESCRIPTION",
        " TROPO PARAMETER NAMES         TROTOT STDDEV", " TROPO PARAMETER UNITS          1e+03  1e+03", "-TROP/DESCRIPTION",
        "+SITE/ID", "*STATION__ PT __DOMES__ T _STATION_DESCRIPTION__ _LONGITUDE _LATITUDE_ _HGT_ELI_ _HGT_MSL_"],
        sites + ["-SITE/ID", "+TROP/SOLUTION", "*STATION__ _____EPOCH____ TROTOT STDDEV"] + solution
        + ["-TROP/SOLUTION", "%=ENDTRO"])
    write("gnss_combine_points.csv", ["name,lat_deg,lon_deg,height_m"],
          ["VALLEY,48.60,15.20,200", "HILL,48.60,15.20,1500", "EAST,47.90,16.60,400"])


def main() -> None:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    rng = random.Random(SEED)
    clim_daily(rng)
    sensor_1hz(rng)
    train_multivariate(rng)
    spatial_points(rng)
    geodesy_points(rng)
    direct_lines(rng)
    long_lines()
    polygon_vertices(rng)
    helmert_points(rng)
    site_points(rng)
    levelling(rng)
    horizontal_network(rng)
    deformation(rng)
    crust_load()
    mining()
    tectonic_plates()
    tides()
    sky()
    orbits()
    spatial_network()
    plan_of_network()
    gnss_observations(random.Random(SEED))
    gnss_products(random.Random(SEED))
    gnss_troposphere(random.Random(SEED))
    gnss_combine()
    gnss_ionosphere(random.Random(SEED))


if __name__ == "__main__":
    main()

"""Generate the SSW day and year register from the runtime and biome catalogs."""
import json
import math
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DATA = ROOT / "Content/GameData/Galaxy"
G = 6.673e-11  # SSW GameStructs.h


def period(body, parent):
    return math.tau * math.sqrt(body["orbit"]**3 / (G * (body["mass"] + parent["mass"])))


def rows():
    catalog = json.loads((DATA / "galaxy.json").read_text())
    keys = set()
    for system in catalog["systems"]:
        for star in system["stellar"]:
            for planet in star["planet"]:
                for body in [planet] + planet["moon"]:
                    keys.add((system["name"], body["name"]))
                    yield system["name"], star, planet, body, True

    # Preserve source-only names separately. Never import aliases as extra planets.
    for file in sorted(DATA.glob("* System/*.json")):
        source = json.loads(file.read_text(encoding="utf-8-sig"))
        star = source.get("star")
        if not isinstance(star, dict):
            continue
        for planet in star.get("planet", []):
            for body in [planet] + planet.get("moon", []):
                key = (source["name"], body["name"])
                if key not in keys:
                    yield source["name"], star, planet, body, False


def register():
    lines = ["# SSW planetary and lunar days", "",
             "Terellian Normal (TN) follows Earth's Gregorian calendar with 24-hour days and leap years. The campaign clock stays on TN everywhere. In these tables, year means the local orbital period measured in TN days. Local seasons and daylight follow the body. Jarnell anchors TN with a 24-hour mean solar day, a 365.2425-day mean Gregorian year and 23.44 degrees of axial tilt.", "",
             "The main catalog has 67 planets and 77 moons in 21 systems. Each row shows the spin period relative to the stars, mean noon-to-noon day, moon orbit around its planet and year around the star. Hours and days use 3,600 and 86,400 seconds respectively. The local clock displays 24 subdivisions regardless of the length of the day.", "",
             "The solar day uses relative angular rates. Eccentric motion changes the instantaneous rate. Synchronized moons rotate once per orbit, including retrograde Altos and Hermes. The rotation estimates for Athenar and Pallas use the median of the five nearest Terran planets in log mass and log radius.", "",
             "Tarsus I and II match Tarsus and Theramin by mass, radius and orbit. Source-only labels are included for comparison. They do not add bodies to the live map. Density flags use a broad 100 to 30,000 kg/m^3 screening range for review. Sizes and masses were left unchanged.", ""]
    previous = None
    seen = set()
    counts = [0, 0]
    for system, star, planet, body, live in rows():
        moon = body is not planet
        key = (system, body["name"])
        assert key not in seen, key
        seen.add(key)
        counts[int(live)] += 1
        if previous != (live, system):
            previous = (live, system)
            lines.extend(["## " + system + ("" if live else " (source only)"), "",
                          "| Body | Orbits | Spin h | Mean solar day h | Lunar orbit TN days | Local year TN days | Notes |",
                          "|---|---|---:|---:|---:|---:|---|"])
        year = period(planet, star)
        month = period(body, planet) if moon else None
        spin = body["rot" if live else "rotation"] * 3600
        assert spin > 0, key
        if live:
            assert math.isclose(year, body["yearSeconds"], rel_tol=1e-8), key
            if moon:
                assert math.isclose(month, body["lunarPeriodSeconds"], rel_tol=1e-8), key
        locked = moon and math.isclose(month, spin, rel_tol=1e-7)
        backward = locked and body.get("retro", False)
        rate = (-1 if backward else 1)/spin - (-1 if planet.get("retro") else 1)/year
        solar = f"{1/abs(rate)/3600:,.3f}" if rate else "stationary"
        if key == ("Jarnell", "Jarnell"):
            # One mean Gregorian year and one mean solar day in Terellian Normal.
            assert math.isclose(year, 365.2425 * 86400, abs_tol=.001)
            assert math.isclose(1/abs(rate), 86400, abs_tol=.001)
            assert math.isclose(body["tilt"], math.radians(23.44))
            assert math.isclose(body["eccentricity"], .0167)
            assert body["radius"] == 6371000 and body["mass"] == 5.9722e24
            port = next(site for site in body["locations"] if site["name"] == "Valtala Port")
            assert abs(math.hypot(*port["position"].values()) - body["radius"]) < 1
        if key == ("Jarnell", "Lanora"):
            assert locked
        notes = []
        if locked:
            notes.append("synchronized" + (", retrograde" if backward else ""))
        if key in (("Athenar","Athenar"), ("Athenar","Pallas")):
            notes.append("estimated")
        density = body["mass"] / (4*math.pi/3 * body["radius"]**3)
        if not 100 <= density <= 30000:
            notes.append(f"check density {density:.3g} kg/m^3")
        if spin <= math.tau * math.sqrt(body["radius"]**3 / (G * body["mass"])):
            notes.append("check spin limit")
        parent = planet if moon else star
        if body["orbit"]*(1-body.get("eccentricity",0)) <= parent["radius"]+body["radius"]:
            notes.append("check authored periapsis")
        fields = [body["name"], parent["name"], f"{spin/3600:,.3f}", solar,
                  (f"{month/86400:,.5f}" if moon else "-"),
                  f"{year/86400:,.3f}", ", ".join(notes)]
        lines.append("| " + " | ".join(fields) + " |")
    expected = {(r["system"],r["body"]) for r in json.loads((DATA/"planet_biomes.json").read_text())["bodies"]}
    assert seen == expected, seen ^ expected
    print("Runtime", counts[1], "source only", counts[0])
    return "\n".join(lines) + "\n"


if __name__ == "__main__":
    (ROOT/"Docs/Alpha/OrbitalDays.md").write_text(register(), encoding="utf-8")

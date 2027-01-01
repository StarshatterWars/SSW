"""Regenerate the native Hyper catalog and survey from the SSW orbital register."""
from collections import Counter
import json
import math
import zlib
from ListOrbitalDays import DATA, ROOT, rows

CATALOG = DATA / "planet_biomes.json"
HOME = ("Jarnell", "Jarnell")
LABELS = {
    "D": "Barren rock", "H": "Arid", "J": "Gas giant", "K": "Protected habitats",
    "L": "Marginal terrestrial", "M": "Earthlike", "N": "Extreme heat", "P": "Glaciated"
}


def flux(star, planet):
    luminosity = star["luminositySolar"]
    e = planet.get("eccentricity", 0.)
    assert luminosity > 0 and planet["orbit"] > 0 and 0 <= e < 1
    return luminosity / planet["orbit"]**2 / math.sqrt(1-e*e)


def initial_inputs(key, row, body):
    # Retain the original palette as the ecological potential, even on frozen worlds.
    palette = row["biomes"]
    if palette == ["GasGiant"]:
        kind, albedo, warming, response = "gas", .45, 0., .12
    elif palette == ["Barren"]:
        kind = "ice" if body.get("planetType") == "Ice" else "rock"
        albedo, warming, response = (.55 if kind == "ice" else .12), 0., .8
    elif row["humidity"] < .25:
        kind, albedo, warming, response = "dry", .33, 12., .45
    else:
        kind, albedo, warming, response = "wet", .30, 33.15, .18
        if key == ("Janus", "Janek"):
            albedo = .40  # SSW cloud cover assumption for the lakeside training world
    return dict(surface=kind, bondAlbedo=albedo, greenhouseK=warming,
                thermalResponse=response, moisture=row["humidity"], potential=palette)


def classify(kind, c, moisture, potential, escape, retained=False):
    if kind == "gas":
        return "J", 0., ["GasGiant"]
    if kind in ("rock", "ice") or escape < 2.5:
        return ("P" if kind == "ice" and c < 0 else "D"), .02, ["Barren"]
    if c >= 80:
        return "N", 0., ["Barren"]
    if c < -30:
        return ("P" if kind == "wet" else "K"), .04, ["Tundra"] if kind == "wet" else ["Barren"]
    if kind == "dry" and -30 <= c < 48 and escape >= 5:
        return "H", min(moisture,.19), ["Desert", "Alpine"]
    if c < -8 or c > 48 or (escape < 5 and not retained):
        return "K", min(.15, moisture), ["Tundra"] if c < 0 else ["Desert"]
    if kind == "dry" or c > 35:
        return "H", min(moisture,.19), ["Desert", "Alpine"]
    if c < 3:
        return "L", moisture, ["Tundra", "Alpine", "Grassland"]
    return "M", moisture, potential


# Evidence for named settlements. These notes never change climate or population.
REVIEW = {

    ("Haiche","Haiche"): "Story | [Campaign 3](../../Content/GameData/Campaigns/03/Actions/10-haiche.txt) describes a sparsely populated desert. Tantalus is a research outpost with an estimated 1,200 people.",
    ("Trocanther","Volante"): "Story | [Campaign 5](../../Content/GameData/Campaigns/05/Actions/10-trocanther-biodomes.txt) specifies pressurized domes and a fiercely hot, corrosive exterior. An estimated 96 miners live in pressure domes.",
    ("Korius","Moneta"): "Gravity | Check mass and radius before assuming Moneta Exchange is a surface city.",
    ("Tarsus","Tarsus"): "Gravity | Check mass and radius against the Tarsus I source record before designing Foundry Port.",
    ("Nephrys","Nergal"): "Gravity | Verify radius units and mass at Basalt Station. The current model omits volcanic heating.",
    ("Janus","Lanos"): "Industry | Depot on barren terrain. Check for sealed facilities before changing class.",
    ("Silessia","Vesta I"): "Industry | Frost Quay produces water ice and oxygen. A cold surface fits its industry.",
}


def stellar_data(source):
    profiles = json.loads((DATA/"stellar_profiles.json").read_text())
    results = {}
    for (system,_), (star,planet,body,live) in source.items():
        if not live:
            continue
        spec = profiles[system]
        sub, group = spec["subclass"], spec["luminosityClass"]
        assert spec["star"] == star["name"] and isinstance(sub,int) and 0 <= sub <= 9
        assert group in ("0","Ia+","Ia","Iab","Ib","II","III","IV","V","VI","VII")
        spectral = star["class"] + str(sub)
        if star["image"].startswith(star["class"]) and star["image"][1:].isdigit():
            assert star["image"] == spectral
        assert star["radius"] == round(spec["radiusSolar"]*695700000)
        temp = spec["temperatureK"]
        assert temp > 0 and spec["radiusSolar"]>0
        light = spec["radiusSolar"]**2 * (temp/5772.)**4
        star["luminositySolar"] = light
        results[system] = dict(system=system, **spec, designation=spectral+" "+group,
                               luminositySolar=round(light,8))
    assert set(results)==set(profiles)
    for (system,_), (star,planet,body,live) in source.items():
        if not live:
            # Historical aliases share their active system's star. Black and
            # Museum are isolated G3 reference scenes outside the live map.
            star["luminositySolar"] = results.get(system,results["Jarnell"])["luminositySolar"]
    return list(results.values())


def atmosphere(body, planet, star, live, code, model, celsius):
    """Bake a reference column once. Gas inventory and composition are SSW estimates."""
    from ListOrbitalDays import period
    spin = body["rot" if live else "rotation"] * 3600
    locked = body is not planet and math.isclose(period(body, planet), spin, rel_tol=1e-7)
    rate = (-1 if locked and body.get("retro") else 1)/spin - (-1 if planet.get("retro") else 1)/period(planet,star)
    gravity = 6.67430e-11 * body["mass"] / body["radius"]**2
    # M and L are wet, H arid, K marginal, P glaciated, N hot. D has no
    # usable air. A J world's datum is a conventional one-bar cloud level.
    column = {"D":0., "P":.8, "K":.3, "M":1., "L":1., "H":.65, "N":2., "J":0.}[code]
    if model["surface"] == "ice":
        column = 0.
    pressure = 1000. if code == "J" else column * 1013.25 * gravity / 9.80665
    if body["name"] == "Jarnell" and live:
        pressure = 1013.25
    gas = 3600. if code == "J" else 287.05
    kelvin = celsius + 273.15
    # Galactic Guide pp. 15-16, with SSW continuous edges between the printed bands.
    ratio = pressure / 1013.25
    kind = ("GasGiant" if code == "J" else "Airless" if not pressure else
            "VeryThin" if ratio < .7 else "Thin" if ratio < .91 else
            "Standard" if ratio <= 1.10 else "Dense" if ratio <= 1.30 else
            "VeryDense" if ratio <= 4.0 else "ExtremelyDense")
    # Habitat planning only. Physical pressure does not establish oxygen content.
    sealed = code not in ("J", "M", "L") or not .7 <= ratio <= 1.3
    return dict(model="SSW-1", type=kind, requiresSealedHabitat=sealed,
                datum="cloud" if code == "J" else "surface",
                meanSolarHourSeconds=round(1/abs(rate)/24,6) if rate else 0.,
                gravityMps2=round(gravity,9), radiusMetres=body["radius"],
                datumHpa=round(pressure,6), specificGasConstant=gas if pressure else 0.,
                scaleHeightMetres=round(gas*kelvin/gravity,3) if pressure else 0.,
                densityKgM3=round(100*pressure/(gas*kelvin),8))


def bake():
    source = {(s,b["name"]):(star,p,b,live) for s,star,p,b,live in rows()}
    data = json.loads(CATALOG.read_text())
    data["stars"] = stellar_data(source)
    ref = flux(*source[HOME][:2])
    survey = ["# Planetary survey", "",
              "Class codes follow the classic Trek convention with the Star Charts glaciated P category. SSW thresholds are estimates. No air chemistry is available to certify breathing conditions.", "",
              " / ".join(k + " " + v for k,v in LABELS.items()), "",
              "Flux is the annual mean relative to Jarnell. Temperatures are model estimates, including a cloud-level radiative estimate for gas giants. Source-only entries are outside the playable catalog.", "",
              "| System | Body | Type | Class | Mean C | Flux | Biomes | Catalog |",
              "|---|---|---|---|---:|---:|---|---|"]
    conflicts = []
    seen = set()
    for row in data["bodies"]:
        key = row["system"],row["body"]
        assert key not in seen
        seen.add(key)
        star, planet, body, live = source[key]
        model = row.get("climateInputs") or initial_inputs(key, row, body)
        a = model["bondAlbedo"]
        assert 0 <= a < 1 and 0 <= model["thermalResponse"] <= 1
        relative = flux(star,planet) / ref
        eq = 255. * (relative*(1.-a)/.70)**.25
        c = eq + model["greenhouseK"] - 273.15
        escape = math.sqrt(2*6.673e-11*body["mass"]/body["radius"])/1000
        code, moisture, palette = classify(model["surface"], c, model["moisture"], model["potential"], escape, model.get("retainsAtmosphere",False))
        row.update(temperatureCelsius=round(c,2), humidity=moisture, biomes=palette,
                   planetClass=code, relativeFlux=round(relative,9), equilibriumK=round(eq,4),
                   thermalResponse=model["thermalResponse"], climateInputs=model,
                   atmosphere=atmosphere(body,planet,star,live,code,model,c),
                   weatherSeed=zlib.crc32("/".join(key).encode("utf-32le")))
        assert row["relativeFlux"]>0 and c > -273.15
        if key == HOME:
            assert code == "M" and row["temperatureCelsius"] == 15
        if body is not planet:
            assert row["bodyType"] == "moon"
        if key == ("Marak","Marak"):
            assert code == "M" and "Aquatic" in palette and "Forest" in palette
        if live and code != "M" and body.get("population",0)>0:
            site = ", ".join(x["name"] for x in body.get("locations",[])) or "Unspecified"
            note = REVIEW.get(key, "Local | Verify local conditions and habitat type before reclassifying.")
            conflicts.append(f"| {key[0]} / {key[1]} | {site} | {code} | {c:.1f} | {body['population']:,} | {note} |")
        survey.append("| " + " | ".join([*key, row["bodyType"],code,f"{c:.1f}",f"{relative:.4g}",
                                           ", ".join(palette),"Game" if live else "Source only"]) + " |")
    survey += ["", "## Campaign settlements", "",
               "Population estimates are design values for the planetary totals. The named installations are included in those totals.",
               "",
               "- [Tantalus](../../Content/GameData/Campaigns/03/Actions/10-haiche.txt) on Haiche has an estimated 1,200 residents, researchers and support personnel.",
               "- [Hell's Kitchen](../../Content/GameData/Campaigns/05/Actions/10-trocanther-biodomes.txt) on Volante has an estimated 96 miners. Four habitat domes, three utility domes and three galleries are already assigned in the campaign roster. The extreme greenhouse offset represents the story's corrosive environment.",
               "- [Garrison](../../Content/GameData/Campaigns/05/Actions/09-garrison-station.txt) has zero surface residents. The military lab is orbital.",
               "- [Ulnar](../../Content/GameData/Campaigns/02/Actions/08-renser-accusation.txt) is a surface city. Renser now orbits at 170 million km to support a temperate climate.",
               "- [Tiger Bay](../../Content/GameData/Campaigns/05/Actions/02-garden.txt) has warm coastal waters. The campaign establishes that Garden retains an atmosphere despite the model's low escape speed estimate.",
               "- [Kolchev](../../Content/GameData/Campaigns/04/Actions/09-kolchev.txt) supports temperate lowlands and cold mountains at Lovo. [Adantar](../../Content/GameData/Campaigns/04/Actions/10-korius.txt) has a cold desert and thin atmosphere.",
               "- [Vestapol](../../Content/GameData/Campaigns/03/Actions/05-grand-concourse.txt) on Borova uses high cloud reflectivity to allow surface habitation.",
               "", "## Settlements to review", "",
               "All populated non-M bodies are shown, including H and L. A class alone cannot establish whether a city needs a dome. Industry and story notes identify settlements already consistent with their environment.", "",
               "| System / body | Site | Class | Mean C | Population | Review | Evidence or next check |", "|---|---|---|---:|---:|---|---|", *conflicts,
               "", "## How the estimates work", "",
               "Run python -B Script/BakePlanetClimates.py after changing galaxy or climate inputs. Edit climateInputs for assumptions. The fields outside that block are generated. The same coordinates and system names used by the orbital register identify the survey entries.",
               "",
               "Each planet receives light from its primary. Luminosity uses the squared stellar radius in solar units times the fourth power of effective temperature relative to 5772 K. See the [stellar register](StellarSurvey.md). The renderer light parameter has no documented bolometric units. Moons share the parent orbit. Mean flux scales as luminosity divided by the squared semimajor axis and by sqrt(1 - e^2), normalized to Jarnell. The survey uses authored eccentricity. The live orbital solver can limit it for clearance.",
               "",
               "For uniform heat redistribution, the effective temperature in kelvin is 255 times the fourth root of relative flux times (1 - Bond albedo) divided by 0.70, with the entire product inside that root. The estimate adds an assumed greenhouse offset. This is a flux-equivalent baseline, not an integrated climate simulation. Janek assumes a Bond albedo of 0.40 for cloud cover. Marak assumes brighter clouds with a Bond albedo of 0.54 so Imperial Harbor can sit on a temperate coast. These values are design choices. Seasonal response uses the fourth root of instantaneous over mean flux, damped by the stored thermal response. Static terrain uses only long-term conditions.",
               "",
               "Albedo, greenhouse effect, moisture availability, escape-speed thresholds, thermal damping and class boundaries are SSW assumptions. The model omits tidal and internal heat, eclipses, detailed circulation and atmospheric chemistry. Class P follows the older Star Charts convention. The class rules are game interpretations.",
               "",
               "See the [eccentric orbit study](https://arxiv.org/abs/2203.11723) for averaging caveats and the [planetary class reference](https://memory-alpha.fandom.com/wiki/Planetary_classification) for the terminology."]
    assert seen == set(source)
    by_key = {(r["system"], r["body"]): r for r in data["bodies"]}
    for key, expected in {
        ("Renser", "Renser"): "M", ("Borova", "Borova"): "M",
        ("Isham", "Garden"): "M", ("Kolchev", "Kolchev"): "M",
        ("Haiche", "Haiche"): "H", ("Korius", "Adantar"): "H",
        ("Trocanther", "Volante"): "N", ("Garrison", "Garrison"): "D",
    }.items():
        assert by_key[key]["planetClass"] == expected, key
    assert "Aquatic" in by_key["Isham", "Garden"]["biomes"]
    assert by_key["Korius", "Adantar"]["temperatureCelsius"] < 0
    assert by_key["Trocanther", "Volante"]["temperatureCelsius"] > 400
    assert source["Renser", "Renser"][2]["locations"][0]["name"] == "Ulnar"
    for key, expected in [(("Haiche", "Haiche"), 1200), (("Trocanther", "Volante"), 96),
                          (("Garrison", "Garrison"), 0)]:
        body = source[key][2]
        assert body["population"] == sum(x["population"] for x in body["locations"]) == expected, key
    CATALOG.write_text(json.dumps(data,indent=2,ensure_ascii=False)+"\n",encoding="utf-8")
    (ROOT/"Docs/Alpha/PlanetSurvey.md").write_text("\n".join(survey)+"\n",encoding="utf-8")
    stars = ["# Stellar register", "",
             "The spectral letter comes from the legacy galaxy. Temperature subclasses use matching artwork labels. Tarset retains its explicit K class despite G3 artwork and uses the K1 subtype shared by the other K stars. Luminosity classes and photospheric radii are SSW estimates. Black and Museum are reference scenes outside this register.", "",
             "The designation combines a temperature subclass and luminosity class. A higher digit within the same spectral letter means a cooler star. Class IV is a subgiant, V a main-sequence dwarf and VI a subdwarf. The data format also accepts 0 or Ia+, Ia, Iab, Ib, II, III and VII. No giant or compact remnant was added just to fill the range.", "",
             "Temperature anchors use the [Pecaut and Mamajek dwarf sequence](https://www.pas.rochester.edu/~emamajek/EEM_dwarf_UBVIJHK_colors_Teff.txt). These are approximations for evolved stars. Reference Sol is G2 V. The calibration uses 5772 K, one solar radius and one solar luminosity.", "",
             "| System | Star | Type | K | Solar radii | Solar luminosities |", "|---|---|---|---:|---:|---:|"]
    for item in data["stars"]:
        stars.append("| {system} | {star} | {designation} | {temperatureK} | {radiusSolar} | {luminositySolar:.3f} |".format(**item))
    (ROOT/"Docs/Alpha/StellarSurvey.md").write_text("\n".join(stars)+"\n",encoding="utf-8")
    print(Counter(r["planetClass"] for r in data["bodies"]))


if __name__ == "__main__":
    bake()

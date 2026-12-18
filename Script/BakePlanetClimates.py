"""Regenerate the native Hyper catalog and survey from the SSW orbital register."""
from collections import Counter
import json
import math
from ListOrbitalDays import DATA, ROOT, rows

CATALOG = DATA / "planet_biomes.json"
HOME = ("Jarnell", "Jarnell")
LABELS = {
    "D": "Barren rock", "H": "Arid", "J": "Gas giant", "K": "Protected habitats",
    "L": "Marginal terrestrial", "M": "Earthlike", "N": "Extreme heat", "P": "Glaciated"
}


def flux(star, planet):
    # Relative main-sequence estimate. The legacy light field is not in watts.
    luminosity = star.get("luminositySolar", (star["mass"] / 2e30)**3.5)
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


def classify(kind, c, moisture, potential, escape):
    if kind == "gas":
        return "J", 0., ["GasGiant"]
    if kind in ("rock", "ice") or escape < 2.5:
        return ("P" if kind == "ice" and c < 0 else "D"), .02, ["Barren"]
    if c >= 80:
        return "N", 0., ["Barren"]
    if c < -30:
        return ("P" if kind == "wet" else "K"), .04, ["Tundra"] if kind == "wet" else ["Barren"]
    if c < -8 or c > 48 or escape < 5:
        return "K", min(.15, moisture), ["Tundra"] if c < 0 else ["Desert"]
    if kind == "dry" or c > 35:
        return "H", min(moisture,.19), ["Desert", "Alpine"]
    if c < 3:
        return "L", moisture, ["Tundra", "Alpine", "Grassland"]
    return "M", moisture, potential


# Evidence for named settlements. These notes never change climate or population.
REVIEW = {
    ("Renser","Renser"): "Orbit | Verify the 20 million km orbit before tuning the atmosphere. The city of Ulnar is occupied in Campaign 2.",
    ("Isham","Garden"): "Story | [Tiger Bay](../../Content/GameData/Campaigns/05/Actions/02-garden.txt) has warm coastal waters and tree-lined streets. Check coastal climate and atmospheric retention. Escape speed is below the model's Class M cutoff.",
    ("Kolchev","Kolchev"): "Story | [Campaign 4](../../Content/GameData/Campaigns/04/Actions/09-kolchev.txt) identifies the capital as the system's only world supporting a human population. Check lowland conditions separately from the northern mountains.",
    ("Haiche","Haiche"): "Story | [Campaign 3](../../Content/GameData/Campaigns/03/Actions/10-haiche.txt) describes a sparsely populated desert. Review the 160 million residents and the tundra palette.",
    ("Garrison","Garrison"): "Story | [Campaign 5](../../Content/GameData/Campaigns/05/Actions/09-garrison-station.txt) says no planet is habitable. Verify Bastion City's population and whether any residents are in sealed habitats.",
    ("Trocanther","Volante"): "Story | [Campaign 5](../../Content/GameData/Campaigns/05/Actions/10-trocanther-biodomes.txt) specifies pressurized domes and a fiercely hot, corrosive exterior. The estimated temperature disagrees.",
    ("Borova","Borova"): "Heat | Check reflectivity and local cooling at Archon Bay. The catalog lists marine food production.",
    ("Korius","Moneta"): "Gravity | Check mass and radius before assuming Moneta Exchange is a surface city.",
    ("Tarsus","Tarsus"): "Gravity | Check mass and radius against the Tarsus I source record before designing Foundry Port.",
    ("Nephrys","Nergal"): "Gravity | Verify radius units and mass at Basalt Station. The current model omits volcanic heating.",
    ("Janus","Lanos"): "Industry | Depot on barren terrain. Check for sealed facilities before changing class.",
    ("Silessia","Vesta I"): "Industry | Frost Quay produces water ice and oxygen. A cold surface fits its industry.",
}


def bake():
    source = {(s,b["name"]):(star,p,b,live) for s,star,p,b,live in rows()}
    data = json.loads(CATALOG.read_text())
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
        code, moisture, palette = classify(model["surface"], c, model["moisture"], model["potential"], escape)
        row.update(temperatureCelsius=round(c,2), humidity=moisture, biomes=palette,
                   planetClass=code, relativeFlux=round(relative,9), equilibriumK=round(eq,4),
                   thermalResponse=model["thermalResponse"], climateInputs=model)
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
    survey += ["", "## Settlements to review", "",
               "All populated non-M bodies are shown, including H and L. A class alone cannot establish whether a city needs a dome. The recommendations below leave settlement populations, masses and orbits unchanged.", "",
               "| System / body | Site | Class | Mean C | Population | Review | Evidence or next check |", "|---|---|---|---:|---:|---|---|", *conflicts,
               "", "## How the estimates work", "",
               "Run python -B Script/BakePlanetClimates.py after changing galaxy or climate inputs. Edit climateInputs for assumptions. The fields outside that block are generated. The same coordinates and system names used by the orbital register identify the survey entries.",
               "",
               "Each planet receives light from its primary. In the absence of luminositySolar, luminosity scales as stellar mass to the power 3.5 relative to Valtala. This main-sequence estimate is uncertain for fictional stars. The renderer light parameter has no documented bolometric units. Moons share the parent orbit. Mean flux scales as luminosity divided by the squared semimajor axis and by sqrt(1 - e^2), normalized to Jarnell. The survey uses authored eccentricity. The live orbital solver can limit it for clearance.",
               "",
               "For uniform heat redistribution, the effective temperature in kelvin is 255 times the fourth root of relative flux times (1 - Bond albedo) divided by 0.70, with the entire product inside that root. The estimate adds an assumed greenhouse offset. This is a flux-equivalent baseline, not an integrated climate simulation. Janek assumes a Bond albedo of 0.40 for cloud cover. Marak assumes brighter clouds with a Bond albedo of 0.54 so Imperial Harbor can sit on a temperate coast. These values are design choices. Seasonal response uses the fourth root of instantaneous over mean flux, damped by the stored thermal response. Static terrain uses only long-term conditions.",
               "",
               "Albedo, greenhouse effect, moisture availability, escape-speed thresholds, thermal damping and class boundaries are SSW assumptions. The model omits tidal and internal heat, eclipses, detailed circulation and atmospheric chemistry. Class P follows the older Star Charts convention. The class rules are game interpretations.",
               "",
               "See the [eccentric orbit study](https://arxiv.org/abs/2203.11723) for averaging caveats and the [planetary class reference](https://memory-alpha.fandom.com/wiki/Planetary_classification) for the terminology."]
    assert seen == set(source)
    CATALOG.write_text(json.dumps(data,indent=2,ensure_ascii=False)+"\n",encoding="utf-8")
    (ROOT/"Docs/Alpha/PlanetSurvey.md").write_text("\n".join(survey)+"\n",encoding="utf-8")
    print(Counter(r["planetClass"] for r in data["bodies"]))


if __name__ == "__main__":
    bake()

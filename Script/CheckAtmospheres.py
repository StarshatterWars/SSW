"""Offline checks for SSW's baked planetary atmosphere and ATIS vocabulary."""
from collections import Counter
from pathlib import Path
import csv
import json
import math
import re
import struct
from BakePlanetClimates import atmosphere
from ListOrbitalDays import DATA, ROOT, rows

src = ROOT / "Source/StarshatterWars"
types = (src / "Util/GameStructs.h").read_text(encoding="utf-8-sig").split("enum class EAtmosphereType")[1].split("};")[0]
reference = {(s,b["name"]):(p,b,star,live) for s,star,p,b,live in rows()}
catalog = json.loads((DATA/"planet_biomes.json").read_bytes())["bodies"]
lookup = {}
for body in catalog:
    key = body["system"],body["body"]
    planet,b,star,live = reference[key]
    a = body["atmosphere"]
    assert key not in lookup and re.search(r"\b"+a["type"]+r"\b",types), key
    lookup[key]=a
    assert a["gravityMps2"]>0 and a["meanSolarHourSeconds"]>0, key
    assert (a["type"]=="Airless") == (a["datumHpa"]==0), key
    if a["type"]=="Airless":
        assert a["requiresSealedHabitat"] and a["densityKgM3"]==0 and a["scaleHeightMetres"]==0
    else:
        assert math.isclose(a["densityKgM3"]*a["gravityMps2"]*a["scaleHeightMetres"],a["datumHpa"]*100,rel_tol=.001),key
    model = body["climateInputs"]
    expected=atmosphere(b,planet,star,live,body["planetClass"],model,body["temperatureCelsius"])
    for prop in ("meanSolarHourSeconds","gravityMps2","datumHpa","type","requiresSealedHabitat"):
        assert expected[prop]==a[prop],(key,prop)
assert set(reference)==set(lookup)
assert lookup["Trocanther","Volante"]["requiresSealedHabitat"]
assert math.isclose(lookup["Jarnell","Jarnell"]["meanSolarHourSeconds"],3600,abs_tol=.01)
regions = {r["name"]:lookup[r["system"],r["parent"]] for r in json.loads((DATA/"terrain_regions.json").read_bytes())["regions"]}
clips = list(csv.DictReader((ROOT/"ArtSource/Audio/Vox/RecordingBatch/ATIS.csv").open(encoding="utf-8-sig")))
keys = {c["Clip"] for c in clips}
assert len(keys)==len(clips) and len({c["Shared voice"] for c in clips})==1
a = (src/"Hyper/AirfieldATIS.h").read_text(encoding="utf-8")
alpha = re.findall(r'TEXT\("([a-zA-Z]+)"\)',a.split("Codes[]={")[1].split("};")[0])
assert len(alpha)==26 and "".join(w[0] for w in alpha)=="ABCDEFGHIJKLMNOPQRSTUVWXYZ"
assert all(w.lower() in keys for w in alpha)
assert all("digit_"+str(i) in keys for i in range(10))
assert set(re.findall(r'TEXT\("([a-z_]+)"\)',a.split("Transmission(")[1].split("Observe(")[0])) <= keys
fields = re.findall(r'\{TEXT\("([^"]+)"\),TEXT\("([^"]+)"\)',(src/"Environment/AirfieldBake.h").read_text())
assert len(fields)==7
for field,region in fields:
    info=regions[region]
    assert info["datumHpa"]>0 and "site_"+field.lower() in keys
    raw=(DATA/"Airfields"/(field+".bin")).read_bytes()
    assert len(raw)==161*161*8+4
    elevation=struct.unpack_from("<f",raw,(161*80+80)*8)[0]
    print(field,round(elevation,1),"m",info["type"],round(info["datumHpa"],1),"hPa at datum")
print(len(lookup),"surveys,",len(regions),"regions,",len(keys),"voice clips",Counter(x["type"] for x in lookup.values()))

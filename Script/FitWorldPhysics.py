"""Audit the playable catalog. Use --apply to refit outliers, then rebake climates and profiles."""
import argparse
import json
import math
import re
from collections import Counter
from ListOrbitalDays import DATA, G, period


def density(b):
    return b["mass"] / (4*math.pi/3*b["radius"]**3)


def fit_mass(b, profile):
    # Broad SSW screening bands in kg/m^3, not composition measurements.
    r = b["radius"]/1e6
    if profile == "GasGiant":
        lo, hi, target = 550, 2500, 1600
        if density(b) > hi:
            # No solid surface anchors on giants. Preserve the gravity well and
            # leave room for stations outside any visible ring system.
            preferred=(b["mass"]/(target*4*math.pi/3))**(1/3)
            edge=max(b["maxrad"],1.)
            limit=min((r["orbit"]/(edge*1.12) for r in b["region"]),default=math.inf)
            b["radius"]=round(min(preferred,limit))
            if density(b)>hi:
                target=hi-1
    elif profile == "Ice":
        lo, hi, target = 900, 6000, min(4300, 1600+450*r)
    else:
        lo, hi, target = 1600, 8000, min(6000, 2800+430*r)
    if not lo <= density(b) <= hi:
        b["mass"] = float(f"{target*4*math.pi/3*b['radius']**3:.10g}")


def spread(p):
    moons=sorted(p["moon"],key=lambda b:b["orbit"])
    if len(moons)<2:
        return
    # Pool adjacent violations in log distance. Preserve orbital order.
    offsets=[0.]
    for a,b in zip(moons,moons[1:]):
        h=1.8*((a["mass"]+b["mass"])/(3*p["mass"]))**(1/3)
        offsets.append(offsets[-1]+math.log((1+h)/(1-h)))
    blocks=[]
    for i,m in enumerate(moons):
        blocks.append([math.log(m["orbit"])-offsets[i],1])
        while len(blocks)>1 and blocks[-1][0]<blocks[-2][0]:
            x,n=blocks.pop()
            y,k=blocks.pop()
            blocks.append([(n*x+k*y)/(n+k),n+k])
    for m,offset,value in zip(moons,offsets,[x for x,n in blocks for _ in range(n)]):
        new=round(math.exp(offset+value))
        if abs(new-m["orbit"])>1:
            m["orbit"]=new

def audit(data):
    stats = Counter()
    profiles=json.loads((DATA/"stellar_profiles.json").read_text())
    for system in data["systems"]:
        for star in system["stellar"]:
            spec=profiles[system["name"]]
            assert spec["star"]==star["name"]
            star["radius"]=round(695700000*spec["radiusSolar"])
            for p in star["planet"]:
                for b in [p]+p["moon"]:
                    old = b["mass"]
                    fit_mass(b, b["worldScapeProfile"])
                    stats["mass"] += int(b["mass"] != old)
                spread(p)
                p["yearSeconds"] = period(p, star)
                for m in p["moon"]:
                    locked = math.isclose(m["rot"]*3600,m["lunarPeriodSeconds"],rel_tol=1.e-7)
                    m["yearSeconds"] = p["yearSeconds"]
                    m["lunarPeriodSeconds"] = period(m,p)
                    if locked:
                        m["rot"] = m["lunarPeriodSeconds"]/3600
                    stats["locked"] += int(locked)
                for sign, field in [(-1,"perihelion"),(1,"aphelion")]:
                    p[field] = round(p["orbit"]*(1+sign*p["eccentricity"]),3)
                for b in [p]+p["moon"]:
                    breakup = math.tau*math.sqrt(b["radius"]**3/(G*b["mass"]))
                    if b["rot"]*3600 <= 1.2*breakup:
                        raise ValueError("Unsafe spin for "+b["name"])
                for m in p["moon"]:
                    hill = p["orbit"]*(1-p["eccentricity"])*(p["mass"]/(3*star["mass"]))**(1/3)
                    roche = 2.44*p["radius"]*(density(p)/density(m))**(1/3)
                    if m["orbit"]*(1+m["eccentricity"]) > .45*hill:
                        raise ValueError("Satellite outside conservative Hill window "+m["name"])
                    if m["orbit"]*(1-m["eccentricity"]) < roche:
                        raise ValueError("Satellite inside fluid Roche limit "+m["name"])
                moons=sorted(p["moon"],key=lambda x:x["orbit"])
                for a,b in zip(moons,moons[1:]):
                    width=(a["orbit"]+b["orbit"])*.5*((a["mass"]+b["mass"])/(3*p["mass"]))**(1/3)
                    if (b["orbit"]-a["orbit"])/width < 3.5:
                        raise ValueError("Tight spacing at "+b["name"])
            planets = sorted(star["planet"], key=lambda x:x["orbit"])
            for inner,outer in zip(planets,planets[1:]):
                if inner["aphelion"]+inner["radius"] >= outer["perihelion"]-outer["radius"]:
                    raise ValueError("Overlapping radial ranges "+inner["name"])
    print(stats)

def run(apply):
    file = DATA/"galaxy.json"
    raw = file.read_bytes().decode("utf-8")
    data = json.loads(raw)
    audit(data)
    # Only replace numeric values, preserving Unreal's serialization and row order.
    numbers = []
    def visit(value):
        if isinstance(value, dict):
            for name, item in value.items():
                if name in {"mass","orbit","radius","rot","yearSeconds","lunarPeriodSeconds","perihelion","aphelion"}:
                    numbers.append((name,item))
                visit(item)
        elif isinstance(value,list):
            for item in value:
                visit(item)
    visit(data)
    values = iter(numbers)
    def update(match):
        name, value = next(values)
        assert name == match[2]
        return match[0] if value == float(match[3]) else match[1]+json.dumps(value)
    new = re.sub(r'("(mass|orbit|radius|rot|yearSeconds|lunarPeriodSeconds|perihelion|aphelion)"\s*:\s*)([-+.\deE]+)',update,raw)
    if json.loads(new)!=data:
        raise ValueError("Unexpected catalog structure")
    if new!=raw:
        if not apply:
            raise ValueError("Catalog outliers. Review and rerun with --apply")
        file.write_bytes(new.encode("utf-8"))


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--apply",action="store_true")
    run(parser.parse_args().apply)

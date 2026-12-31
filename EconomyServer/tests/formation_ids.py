"""Check deployed OOB identities and the task force index without loading Unreal."""
import json
import re
from pathlib import Path
from sys import argv

root = Path(argv[1]) / "Campaigns"
tasks = json.loads((root / "AllianceTaskForces.json").read_bytes())
catalog, numbers, names = {}, {}, set()
for path in sorted((root / "OOB").glob("*.json")):
    rows = json.loads(path.read_bytes())
    ids = {(r["Type"], r["Id"]): r for r in rows}
    assert len(ids) == len(rows), path
    assert len({(r["Type"],r.get("PersistentRow",r["Row"])) for r in rows}) == len(rows)
    catalog[path.stem]=ids
    assert len({(r["Type"],r["Name"].casefold()) for r in rows})==len(rows)
    for r in rows:
        if r["Type"].endswith("_SQUADRON"):
            assert r["Id"] not in numbers and r["Name"].casefold() not in names
            numbers[r["Id"]]=r
            names.add(r["Name"].casefold())
        if "PersistentRow" in r:
            assert re.match(r"^\d+",r["PersistentRow"])
            assert r["Row"] == r["DisplayName"] and r["Row"].startswith(str(r["Id"]))
    if path.stem == "Alliance":
        for key, task in tasks.items():
            parent, kind, number = key.split("/")
            g = ids[kind, int(number)]
            assert g["ParentId"] == int(parent) and g["Name"] == task["Formation"], key
        assert ids["ATTACK_SQUADRON",45]["Name"]=="Razorbacks"
        assert ids["ATTACK_SQUADRON",47]["Name"]=="Lancers"
        assert ids["BATTLE_GROUP",14]["Name"]=="Stormwind"
    if path.stem == "Hegemony":
        assert ids["BATTLE_GROUP",15]["Name"]=="Omega"
        for parent in (5000,6000,7000):
            for i in range(1,5):
                assert ids["INFRASTRUCTURE",parent+i]["ParentId"]==parent
    print(path.stem, len(ids), "unique formations")
print(len(numbers), "globally unique squadron names and numbers")
# Resolve selected forces and descend their parent links before checking campaign actions.
for path in sorted(root.glob("0[2-5]/campaign.json")):
    deployed = {}
    for force in json.loads(path.read_bytes())["combatant"]:
        navy = {"Marakan":"Hegemony", "Terellian":"Alliance", "Pirate":"Pirates", "Zolon":"Zolons"}.get(force["name"],force["name"])
        roster = catalog[navy]
        selected = {(group["type"],group["id"]) for group in force["group"]}
        if navy=="Hegemony" and path.parent.name in ("04","05"):
            networks={roster[key]["Name"] for key in selected if key[0]=="INFRASTRUCTURE"}
            assert ("Isham Farcaster Network" in networks)==(path.parent.name=="05")
            assert ("Loris Farcaster Network" in networks)==(path.parent.name=="04")
        assert selected <= roster.keys(), (path,navy,selected-roster.keys())
        while True:
            children = {key for key,g in roster.items() if (g["ParentType"],g["ParentId"]) in selected}
            if children <= selected:break
            selected |= children
        for key in selected:
            g=roster[key]
            deployed.setdefault((g["Iff"],*key),[]).append(g)
    count=0
    for a in json.loads((path.parent/"actions.json").read_bytes())["actions"]:
        for role,side in (("asset","team"),("target","targetIff")):
            kind=a[role+"Type"].upper()
            n=a[role+"Id"]
            if not n or not kind.endswith("_SQUADRON"):continue
            assert numbers[n]["Type"]==kind,(path,a["id"],kind,n)
            if a["type"] not in ("mission","intel","zone","system"): continue
            hits=deployed.get((a[side],kind,n),[])
            assert len(hits)==1,(path,a["id"],a[side],kind,n)
            count+=1
        if path.parent.name=="04" and a["id"] in (65,66,106,107,130,150):
            group=deployed[a["team"],a["assetType"].upper(),a["assetId"]]
            assert len(group)==1 and group[0]["ParentId"]==6
    print(path.parent.name, count, "deployed squadron references")
for faction,lesson,name,region in (("Marakan","T4","Osprey","Tiger Bay"),("Marakan","AT3","Vandals","Senesca"),
                                    ("Dantari","T4","Adanis","Telmera"),("Dantari","AT3","Red Claws","Jalah")):
    scene=json.loads((root/"Training"/faction/"Scenes"/(lesson+".json")).read_bytes())
    assert any(e["name"]==name and e["regionName"]==region for e in scene["element"])
    assert all(e["squadron"]!="Avengers" for e in scene["element"])

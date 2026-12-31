"""Check deployed OOB identities and the task force index without loading Unreal."""
import json
import re
from pathlib import Path
from sys import argv

root = Path(argv[1]) / "Campaigns"
tasks = json.loads((root / "AllianceTaskForces.json").read_bytes())
for path in sorted((root / "OOB").glob("*.json")):
    rows = json.loads(path.read_bytes())
    ids = {(r["Type"], r["Id"]): r for r in rows}
    assert len(ids) == len(rows), path
    assert len({(r["Type"],r.get("PersistentRow",r["Row"])) for r in rows}) == len(rows)
    for r in rows:
        if "PersistentRow" in r:
            assert re.sub(r"^\d+\w*", "", r["PersistentRow"]) == re.sub(r"^\d+\w*", "", r["Row"])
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

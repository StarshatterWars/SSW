"""Exercise the private roster with a disposable local world."""
import json
from pathlib import Path
import sys
import tempfile
from urllib.parse import urlsplit
import packaged_fleet as pkg
from timeline_audit import running
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from admin_report import collect, publish

with tempfile.TemporaryDirectory() as tmp:
    state = Path(tmp)
    with running(Path(sys.argv[1]).resolve(),pkg.DATA,state) as call:
        world = pkg.bootstrap(call,state)
        call("/v1/ops/roster",expected=403,authority=False)
        call("/v1/ops/roster",expected=403)
        call("/v1/universe/definitions",expected=403)
        definitions = call("/v1/universe/definitions",regional=True)
        assert definitions["worldId"]==world
        assert set(definitions)=={"worldId","agents","oob"}
        assert definitions["agents"]==json.loads((pkg.DATA/"Agents/agents.json").read_bytes())
        assert definitions["oob"]=={p.stem:json.loads(p.read_bytes()) for p in (pkg.DATA/"Campaigns/OOB").glob("*.json")}
        packet = collect(state,urlsplit(call.endpoint).port)
        target = state/"status.json"
        publish(target,packet)
        raw = target.read_text()
        for key in ("regional.key","authority.key"):
            assert (state/key).read_text().strip() not in raw
        snapshot = json.loads(raw)["snapshot"]
        tables = snapshot["roster"]
        counts = {k:len(v) for k,v in tables.items()}
        print(counts)
        for k in ("Sites","Systems","Regions","Farcasters","Fields"):
            assert counts[k]==snapshot["catalog"]["asteroidFields" if k=="Fields" else k.lower()]
        assert counts["Agents"]==len(json.loads((pkg.DATA/"Agents/agents.json").read_bytes()))>0
        groups = {g[1]:g for g in tables["Groups"]}
        assert len(groups)==counts["Groups"]>0
        for gid,g in groups.items():
            assert sum(s[4]==gid for s in tables["Ships"])==g[5]
        assert all(r[4] in groups for r in tables["Ships"])
        assert any(g[0]=="Orison" and g[5]==4 for g in groups.values())
        if len(sys.argv)>2:
            with Path(sys.argv[2]).open("x") as sample:
                json.dump(tables,sample)
        print("PASS",len(raw),"bytes")

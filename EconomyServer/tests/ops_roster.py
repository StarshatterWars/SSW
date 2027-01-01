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
        call("/v1/universe/catalog",expected=403,authority=False)
        launch = call("/v1/universe/catalog")
        assert launch["worldId"]==world and launch["schema"]==1
        assert json.loads(launch["payload"])==definitions
        assert len(launch["checksum"])==16
        index=call("/v1/universe/catalog/index")
        assert index["worldId"]==world and index["checksum"]==launch["checksum"]
        key=index["tables"]["ships:Ships/ships"]
        single=call("/v1/universe/catalog/"+key)
        assert single["tables"]=={key:definitions["ships"]["Ships/ships"]}
        call("/v1/universe/catalog/"+"0"*16,expected=409)
        print("Manifest and isolated ship design fetch verified",len(single["tables"][key]))
        assert definitions["worldId"]==world
        assert set(definitions)=={"worldId","agents","oob","skills","production","ships","galaxy","shipFits","awards","components","weapons","mining","services","guilds","commerce"}
        assert len(json.dumps(definitions,separators=(",",":")).encode()) <= 8388608
        for category,name in (("ships","Ships/ships"),("galaxy","Galaxy/galaxy")):
            assert definitions[category][name]==json.loads((pkg.DATA/(name+".json")).read_bytes())
        print("Managed galaxy and ship design parity passed")
        files = ('Cargo/cargo', 'Cargo/recipes', 'Production/facilities', 'Production/factories', 'Production/blueprints', 'Production/blueprint_services')
        assert definitions["production"]=={f:json.loads((pkg.DATA/(f+".json")).read_bytes()) for f in files}
        assert definitions["skills"]=={f.stem:json.loads(f.read_bytes()) for f in (pkg.DATA/"Skills").glob("*.json")}
        assert definitions["agents"]==json.loads((pkg.DATA/"Agents/agents.json").read_bytes())
        assert definitions["oob"]=={p.stem:json.loads(p.read_bytes()) for p in (pkg.DATA/"Campaigns/OOB").glob("*.json")}
        stamp = call("/v1/universe")
        belt = json.loads((pkg.DATA/"Galaxy/asteroid_fields.json").read_bytes())["Jarnell Outer Belt"]
        field = belt["id"]
        claim = dict(action="extract_asteroid",id="ops-test",worldId=world,
                     catalogVersion=stamp["catalogVersion"],asteroidDay=stamp["asteroidDay"],
                     fieldId=field,rock=0,expectedRemaining=1.,fraction=.25)
        reply = call("/v1/commands",claim)
        assert reply["remaining"]==.75
        call("/v1/commands",dict(claim,id="ops-empty",rock=1,fraction=1.))
        assert call("/v1/ops/roster",regional=True)["Pilots"]==[]
        for uid in ["a"*32,"b"*32]:
            call("/v1/universe/pilot",dict(action="register",authorityId="c"*32,worldId=world,
                 principal="EOS:"+uid),regional=True)
        def sortie(leader,wing):
            route="/v2/campaigns/"
            run=call(route+"create",dict(campaignId="2",pilotId=leader,mode="coop",public=True),graduate=leader)["worldId"]
            sessions=[call(route+"join",dict(worldId=run,pilotId=name),graduate=name)["session"] for name in (leader,wing)]
            call(route+"sortie",dict(worldId=run,missionId="Patrol",attemptId="1",expectedStep=0,aircraft=["A","B","C"]),session=sessions[0])
            return run,sessions
        run,keys=sortie("1:Aria","1:Ben")
        sortie("1:Carl","1:Dana")
        call("/v2/campaigns/leave",dict(worldId=run),session=keys[1])
        packet = collect(state,urlsplit(call.endpoint).port)
        target = state/"status.json"
        publish(target,packet)
        raw = target.read_text()
        for key in ("regional.key","authority.key"):
            assert (state/key).read_text().strip() not in raw
        snapshot = json.loads(raw)["snapshot"]
        tables = snapshot["roster"]
        counts = {k:len(v) for k,v in tables.items()}
        assert "EOS:" not in raw and "c"*32 not in raw
        assert counts["Ship fits"]==3 and counts["Grades"]==5
        assert all(len(r)==8 and r[7]>0 for r in tables["Missions"])
        assert counts["Pilots"]==2 and len({r[1] for r in tables["Pilots"]})==2
        assert counts["Missions"]==2 and counts["Aircrew"]==6
        assert sorted(r[2:6] for r in tables["Missions"])==[[1,1,1,0],[2,1,0,0]]
        assert all(token not in raw for token in keys)
        assert [r[2] for r in tables["Aircrew"] if r[1]=="1:Ben"]==["Lost"]
        print(counts)
        production=definitions["production"]
        assert counts["Items"]==len(production["Cargo/cargo"])
        assert counts["Recipes"]==len(production["Cargo/recipes"])
        assert counts["Blueprints"]==len(production["Production/blueprints"])
        products={r[1] for r in tables["Items"]}
        recipes={r[0]:r[1] for r in tables["Recipes"]}
        assert all(product in products for product in recipes.values())
        assert counts["Production"]==len(production["Production/facilities"])+len(production["Production/factories"])
        assert all(set(r[11])<=recipes.keys() for r in tables["Production"])
        assert sum(r[6] for r in tables["Production"])==call("/status")["activeJobs"]
        offers={r["Recipe"]:r for r in production["Production/blueprints"]}
        for _,key,price,copy,runs in tables["Blueprints"]:
            offer=offers[key]
            assert key in recipes and (price,copy,runs)==(offer["OriginalPrice"],offer["CopyPrice"],offer["CopyRuns"])
        books=definitions["skills"]
        basic={r["SkillTypeID"]:r for r in books["skillbooks"]}
        advanced={r["SkillTypeID"]:r for r in books["advanced_skillbooks"]}
        assert counts["Skills"]==len(books["skills"])==len(basic)==len(advanced)
        for row in tables["Skills"]:
            assert row[6]==basic[row[2]]["BasePrice"] and row[7]==advanced[row[2]]["BasePrice"]
        assert tables["Training"]==[[i,t] for i,t in enumerate(books["training"]["LevelSeconds"],1)]
        for k in ("Sites","Systems","Regions","Farcasters","Fields"):
            assert counts[k]==snapshot["catalog"]["asteroidFields" if k=="Fields" else k.lower()]
        profiles = {(p["system"],p["body"]):p for p in json.loads((pkg.DATA/"Galaxy/planet_biomes.json").read_bytes())["bodies"]}
        worlds = tables["Planets"]
        assert len(worlds)==len({(r[1],r[0]) for r in worlds})==144
        assert sum(r[2]=="Moon" for r in worlds)==77
        for row in worlds:
            source=profiles[row[1],row[0]]
            assert row[8]==source["atmosphere"] and row[9]["weatherSeed"]==source["weatherSeed"]
            assert row[6]==row[8]["datumHpa"] and row[7]==source["temperatureCelsius"]
        rocks = {r[0]:r for r in tables["Rocks"] if r[1]==field}
        assert len(rocks)==len(belt["rocks"])
        assert counts["Rocks"]==sum(f[3] for f in tables["Fields"])
        assert rocks[0][3:7]==["Partial",reply["grade"],.75,reply["radiusScale"]]
        assert rocks[0][7]==belt["rocks"][0][3]*.75
        assert rocks[1][3]=="Depleted" and rocks[1][5:8]==[0,0,0]
        assert rocks[2][3]=="Full" and rocks[2][5:7]==[1,1]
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

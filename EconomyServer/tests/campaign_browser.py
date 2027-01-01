"""Offline browser, graduation, naval station and final-seat race regression."""
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import sys
import tempfile
from timeline_audit import running

route = "/v2/campaigns/"


def test(exe, data, fixture, state):
    def browse(pilot):
        response = call(route+"browse", {"pilotId": pilot})
        assert not response["qualified"]
        return {row["worldId"]: row for row in response["campaigns"]}

    def join(world, pilot, status=200):
        return call(route+"join", dict(worldId=world, pilotId=pilot), status, graduate=pilot).get("session")

    with running(exe, data, state) as call:
        call("/v1/commands", dict(action="bootstrap_npc", format="SSW-UE-NPC-1",
             sourceId="audit", handoffId="fixture", snapshot=json.loads(fixture.read_bytes())))
        system = call("/v1/universe/systems/Janus")["system"]
        [carrier] = [r["trainingCarrier"] for b in system["bodies"] for r in b["regions"]
                     if b["name"] == r["name"] == "Janek"]
        scene = json.loads((data/"Campaigns/01/Scenes/FreeFlight.json").read_bytes())
        [ship] = [e for e in scene["element"] if e["name"] == carrier["name"]]
        assert ship["zoneLock"] and ship["regionName"] == "Janek" and ship["design"] == carrier["design"] == "Mentor"
        assert [ship["location"][k] for k in "xyz"] == carrier["offsetM"]
        assert carrier["permanent"] and carrier["facilities"] == ["launch", "recovery"]
        [design] = [d for d in json.loads((data/"Ships/ships.json").read_bytes()) if d["ShipName"] == ship["design"]]
        assert design["Abrv"] == "CVL" and not design["Quantum"] and design["Scale"] == 1
        assert len(design["FlightDeck"]) == 4
        for lane in (0,1):
            launch, recovery = (design["FlightDeck"][lane+i] for i in (0,2))
            assert launch["bLaunchDeck"] and recovery["bRecoveryDeck"]
            points = [*reversed(recovery["ApproachPoints"]),recovery["StartPoint"],recovery["EndPoint"],
                      launch["StartPoint"],launch["EndPoint"]]
            assert all(pt["X"] == (32 if lane==0 else -32) and pt["Y"] == 4 for pt in points)
            assert all(a["Z"]<b["Z"] for a,b in zip(points,points[1:]))
        print("Mentor matches the orbital catalog and Free Flight. Both approach and launch paths are straight.")
        garden=call("/v1/universe/systems/Isham")["system"]
        [other]=[r["trainingCarrier"] for b in garden["bodies"] for r in b["regions"]
                 if b["name"]==r["name"]=="Garden"]
        for station, navy, path, craft, factor in [(carrier,"Alliance","01","Falcon",1),
                (other,"Hegemony","Training/Marakan","Raptor",2)]:
            roster=json.loads((data/f"Campaigns/OOB/{navy}.json").read_bytes())
            [school]=[r for r in roster if r["Name"]==station["name"]]
            wings=[r for r in roster if r["ParentType"]==school["Type"] and r["ParentId"]==school["Id"]]
            assert len(wings)==2 and all(w["Unit"][0]["UnitCount"]==6 for w in wings)
            [wing]=[w for w in wings if w["Id"]==school["Id"]]
            assert school["Unit"][0]["UnitClass"]=="Carrier" and school["Unit"][0]["UnitDesign"]==station["design"]
            assert [r["UnitName"] for g in roster for r in g["Unit"] if r["UnitRegnum"]==station["registry"].split("-")[1]]==[station["name"]]
            assert wing["Unit"][0]["UnitDesign"]==craft and wing["Unit"][0]["UnitCount"]==6
            alliance = station["design"] == "Mentor"
            mobile = "AvengerCVL" if alliance else "VarkeshFCL"
            [group] = [g for g in roster if g["Type"]=="FLEET" and g["Id"]==(91 if alliance else 92)]
            assert group["Intel"]=="RESERVE" and group["Region"]==("Jarnell" if alliance else "Marak")
            assert len(group["Unit"])==16 and sum(u["UnitDesign"]==mobile for u in group["Unit"])==10
            assert all(sum(u["UnitRegnum"]==v["UnitRegnum"] for r in roster for v in r["Unit"])==1 for u in group["Unit"])
            if not alliance: assert any(w["EmpireId"]=="Dantari" and w["Id"]==904 for w in wings)
            [group] = [g for g in roster if g["Type"]=="CARRIER_GROUP" and any(u["UnitDesign"] == mobile for u in g["Unit"])]
            assert group["Type"] == "CARRIER_GROUP" and group["ParentType"] == "FLEET"
            [fleet] = [g for g in roster if g["Type"] == "FLEET" and g["Id"] == group["ParentId"]]
            assert group["Region"] == fleet["Region"]
            screen = ["Aegis", "Berents", "Berents"] if alliance else ["Praesidium", "Tiger", "Tiger"]
            assert [u["UnitDesign"] for u in group["Unit"]] == [mobile, *screen]
            [airwing] = [g for g in roster if g["ParentType"] == group["Type"] and g["ParentId"] == group["Id"]]
            squadrons = [g for g in roster if g["ParentType"] == "WING" and g["ParentId"] == airwing["Id"]]
            assert len(squadrons) == 2 and all(g["Region"] == group["Region"] for g in squadrons)
            aircraft = {u["UnitDesign"]: u["UnitCount"] for g in squadrons for u in g["Unit"]}
            assert aircraft == ({"Falcon": 12, "Stormhawk": 12} if alliance else {"Viper": 12, "Raptor": 12})
            catalog = {r["Row"]: r for r in json.loads((data/"Ships/ships.json").read_bytes())}
            assert catalog[mobile]["Quantum"] and not catalog[station["design"]]["Quantum"]
            assert catalog[mobile]["FlightDeck"] == catalog[station["design"]]["FlightDeck"]
            for layout in (catalog[mobile],catalog[station["design"]]):
                assert len(layout["Drive"][0]["Ports"]) == 4
                assert len(layout["Navlight"][0]["Beacons"]) == 8
                jets=layout["Thruster"][0]["Ports"]
                assert len(jets)==28 and len({port["PointName"] for port in jets})==28
                assert {j["Direction"] for j in jets}=={"LEFT","RIGHT","FORE","AFT","TOP","BOTTOM"}
                assert all(sum(c["Type"]==kind for c in layout["Computer"])==3 for kind in ("TACTICAL","COMMUNICATIONS"))
                assert layout["DeathSpiral"] and layout["Shield"] and layout["Power"]
            assert len(catalog[mobile]["Weapon"])==4 and not catalog[station["design"]]["Weapon"]
            print(group["Name"], "mobile carrier, screen, ship systems and squadrons passed")
            t=json.loads((data/f"Campaigns/{path}/Scenes/T2.json").read_bytes())
            assert t["id"]==900003 and t["scene"]=="T2" and t["missionRegion"]==school["Region"]==wing["Region"]
            host,squad,spare,student,*escorts=t["element"]
            def verify_screen(scene, carrier_name, units):
                members = [e for e in scene["element"] if e.get("roleName")==("FLEET" if scene.get("scene")=="Intro" else "ESCORT") and e.get("commander")==carrier_name]
                assert sorted((e["name"],e["design"]) for e in members)==sorted((u["UnitName"],u["UnitDesign"]) for u in units)
                carrier_element = next(e for e in scene["element"] if e["name"]==carrier_name)
                for e in members:
                    assert e["iFFCode"]==carrier_element["iFFCode"] and e["regionName"]==carrier_element["regionName"]
                    assert abs(e["location"]["x"]-carrier_element["location"]["x"])>=15000 or carrier_name==group["Name"] or scene.get("scene")=="Intro"
            duty = school["Unit"][1:]
            assert len(duty)==3
            for u in duty:
                for field in ("UnitName","UnitRegnum"):
                    assert sum(v[field]==u[field] for r in roster for v in r["Unit"])==1
            for folder in ([path] if alliance else [path,"Training/Dantari"]):
                for lesson in ("T1","T2","T3"):
                    verify_screen(json.loads((data/f"Campaigns/{folder}/Scenes/{lesson}.json").read_bytes()),host["name"],duty)
            if alliance:
                intro = json.loads((data/"Campaigns/01/Scenes/Intro.json").read_bytes())
                verify_screen(intro,"Mentor",duty)
                assert intro["missionRegion"]=="Janek" and not any(e["eventType"]=="JUMP" for e in intro["event"])
                verify_screen(json.loads((data/"Campaigns/01/Scenes/FreeFlight.json").read_bytes()),host["name"],duty)
            assignment = "62-OuterPicket" if alliance else "63-AshenGate"
            verify_screen(json.loads((data/f"Missions/{assignment}.json").read_bytes()),group["Name"],group["Unit"][1:])
            assert {squad["name"],spare["name"]}=={w["Name"] for w in wings}
            assert squad["count"]==spare["count"]==6
            assert host["name"]==squad["carrier"]==station["name"]==student["navpoint"][-1]["objectiveName"]
            assert squad["name"]==student["squadron"]==wing["Name"] and student["design"]==craft
            assert student["player"]==student["count"]==1 and student["alert"]
            assert host["zoneLock"] and host["iFFCode"]==station["iff"]==school["Iff"]
            [hull]=[h for h in json.loads((data/"Ships/ships.json").read_bytes()) if h["ShipName"]==station["design"]]
            for lane in range(2):
                out,into=[hull["FlightDeck"][lane+i] for i in (0,2)]
                assert out["Slots"][0]["Location"]["Z"]==116*factor
                assert into["EndPoint"]["Z"]==-30*factor and into["StartPoint"]["Z"]==-30*factor-1670
                assert into["EndPoint"]["X"]==out["StartPoint"]["X"]==(32 if not lane else -32)*factor
        print("Both OOB schools, T2 rosters, parked launch and landing positions passed.")
        seed = dict(pilotId="host", mode="coop", campaignId="2", graduate=True)
        call(route+"create", seed, 403)
        call(route+"create", dict(seed, mode="solo", public=True), 403, graduate="host")
        private, public, solo = [call(route+"create", dict(seed, mode=m, public=p),
                                     graduate="host")["worldId"]
                                 for m, p in [("coop", False), ("coop", True), ("solo", False)]]
        assert set(browse("host")) == {private, public, solo}
        assert set(browse("other")) == {public}
        assert browse("host")[solo]["capacity"] == 1
        owner = join(private, "host")
        call(route+"grant", dict(worldId=private, memberId="cadet"), session=owner)
        assert browse("cadet")[private]["invited"]
        for world, pilot in [(private,"cadet"), (public,"cadet"), (solo,"host")]:
            call(route+"join", dict(worldId=world, pilotId=pilot, graduate=True), 403, graduate="wrong")
        assert browse("host")[private]["pilots"] == 1
        join(private, "cadet")
        assert browse("cadet")[private]["member"]
        for i in range(6):
            join(public, str(i))
        def race(pilot):
            try:
                join(public, pilot)
                return 1
            except AssertionError as e:
                assert e.args[0] == (route+"join",409,200), e
                return 0
        with ThreadPoolExecutor(2) as pool:
            assert sum(pool.map(race, ["a","b"])) == 1
        join(public, "host")
        join(public, "0")
        join(public, "absent", 409)
        row = browse("other")[public]
        assert row["pilots"] == row["capacity"] == row["online"] == 8
        assert "session" not in row and "members" not in row
        print("Training, invitation privacy, public discovery, eighth-seat race and reconnect passed.")
    with running(exe, data, state) as call:
        assert browse("other")[public]["online"] == 0
        assert browse("cadet")[private]["member"]
        join(public, "other", 409)
        leader = join(public, "host")
        call(route+"revoke", dict(worldId=public, memberId="0"), session=leader)
        assert public not in browse("0")
        join(public, "0", 403)
        call(route+"grant", dict(worldId=public, memberId="0"), session=leader)
        join(public, "0")
        print("Browser and membership survive restart, leases cleared.")


if __name__ == "__main__":
    if not __debug__:
        raise SystemExit("Assertions required")
    with tempfile.TemporaryDirectory(prefix="ssw-browser-") as tmp:
        test(*(Path(p).resolve() for p in sys.argv[1:4]), Path(tmp))

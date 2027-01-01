"""Production loopback service, throwaway catalog and checkpoints. No Internet or rendering."""
import json, math, shutil, socket, subprocess, sys, tempfile, time, urllib.request, urllib.error
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

exe, source, fixture=sys.argv[1:]
def request(path,body=None,status=200,regional=True):
    headers={"X-SSW-Authority":key,"Content-Type":"application/json"}
    if regional:headers["X-SSW-Regional"]=regional_key
    req=urllib.request.Request(url+path,headers=headers,data=None if body is None else json.dumps(body).encode())
    try:
        with urllib.request.urlopen(req,timeout=10) as res:
            assert res.status==status,(path,status)
            return json.load(res)
    except urllib.error.HTTPError as e:
        if status!=e.code:raise AssertionError((path,e.code,e.read())) from e
        e.close()
def send(action,status=200,regional=True,**kw):
    return request("/v1/commands",dict(action=action,worldId=world,**kw),status,regional)
def read(system):
    return request("/v1/universe/systems/"+system)
def sites(system):
    return {x["id"]:x for x in read(system)["system"]["sites"]}

with tempfile.TemporaryDirectory() as tmp:
    root=Path(tmp)
    data=root/"data"
    for folder in ("Galaxy","Production","Cargo","Ships","Campaigns/OOB"):
        (data/folder).mkdir(parents=True)
        for f in (Path(source)/folder).glob("*.json"):shutil.copyfile(f,data/folder/f.name)
    for restart in range(4):
        if restart==2:
            # Change the display label, keeping the permanent facility key.
            f=data/"Production/facilities.json"
            rows=json.loads(f.read_bytes())
            rows[0]["FacilityType"]="Updated refinery"
            f.write_text(json.dumps(rows))
        if restart==3:
            # Exercise a real region rename in an isolated catalog, including
            # both gate directions and the associated background mine.
            for relative in ("Galaxy/galaxy.json","Galaxy/asteroid_fields.json",
                             "Galaxy/farcasters.json","Cargo/background_mining.json"):
                f=data/relative
                raw=f.read_bytes()
                assert b"Jarnell Outer Belt" in raw
                f.write_bytes(raw.replace(b"Jarnell Outer Belt",b"Jarnell Test Belt"))
        with socket.socket() as sock:
            sock.bind(("127.0.0.1",0))
            url=f"http://127.0.0.1:{sock.getsockname()[1]}"
        proc=subprocess.Popen([exe,"--data",str(data),"--state",tmp,"--port",url.split(":")[-1],"--await-bootstrap"])
        try:
            key=regional_key=""
            for _ in range(300):
                assert proc.poll() is None
                try:request("/status");break
                except OSError:time.sleep(.05)
            key=(root/"authority.key").read_text().strip()
            regional_key=(root/"regional.key").read_text().strip()
            if not restart:
                request("/v1/commands",dict(action="bootstrap_npc",format="SSW-UE-NPC-1",sourceId="offline",
                    handoffId="persistence-fixture",snapshot=json.loads(Path(fixture).read_bytes())))
            header=request("/v1/universe")
            world=header["worldId"]
            local=sites("Janus")
            if not restart:
                all_sites={}
                for record in header["systems"]:
                    snap=read(record["name"])
                    assert snap["catalogVersion"]==header["catalogVersion"]
                    assert snap["siteVersion"]==header["siteVersion"] and snap["worldId"]==world
                    regions={r["name"]:(r,b) for b in snap["system"]["bodies"] for r in b["regions"]}
                    for site in snap["system"]["sites"]:
                        assert site["id"] not in all_sites
                        all_sites[site["id"]]=site
                        region,body=regions[site["region"]]
                        if "offsetM" in site:
                            expected=[a+b for a,b in zip(region["systemPositionM"],site["offsetM"])]
                        else:
                            x,y,z=site["bodyFixedM"]
                            spin=body["rotationSeconds"]
                            phase=math.tau*math.remainder(snap["stardateSeconds"],spin)/spin if spin else 0
                            horizontal=complex(x,y)*complex(math.cos(phase),math.sin(phase))
                            tilt=body["tiltRad"]
                            vertical=complex(horizontal.imag,z)*complex(math.cos(tilt),math.sin(tilt))
                            expected=[a+b for a,b in zip(body["systemPositionM"],(horizontal.real,vertical.real,vertical.imag))]
                        assert math.dist(expected,site["systemPositionM"])<.05,site["id"]
                for site_id,site in all_sites.items():
                    if "peerId" in site:assert all_sites[site["peerId"]]["peerId"]==site_id
                print(len(all_sites),"unique anchors and reciprocal gate references verified")
            ground="ground/Janek/Janek Port"
            gate="gate/Janek/Alystra"
            other=local[gate]["peerId"]
            assert local[ground]["bodyFixedM"] and local[other]["peerId"]==gate
            secondary=sites("Radix")["ground/Radix/Canyon Exchange"]
            depot=next(x for x in sites("Jarnell").values() if x["kind"]=="Station")
            anchors={x["id"]:x.get("bodyFixedM",x.get("offsetM")) for x in (local[gate],local[other],secondary,depot)}
            if restart:assert anchors==baseline
            else:baseline=anchors
            assert sites("Jarnell")["ground/Jarnell/Valtala Port"]
            assert any(x["kind"]=="Station" for x in sites("Jarnell").values())
            if not restart:
                ver=header["siteVersion"]
                first=local[ground]
                cmd=dict(siteId=ground,version=0,siteVersion=ver,id="change1",owner="Alliance",damageDelta=.6)
                send("update_site",403,False,**cmd)
                res=send("update_site",**cmd)
                assert send("update_site",**cmd)==res
                send("update_site",400,**dict(cmd,id="stale"))
                send("update_site",400,**dict(cmd,siteId="mission/temporary",id="invalid"))
                send("update_site",**dict(cmd,version=1,id="repair1",damageDelta=-.2))
                time.sleep(1.05)
            else:
                assert first["bodyFixedM"]==local[ground]["bodyFixedM"]
                assert math.dist(first["systemPositionM"],local[ground]["systemPositionM"])>1
                assert math.isclose(local[ground]["damage"],.4) and local[ground]["repaired"]==.2
                assert local[ground]["owner"]=="Alliance" and local[ground]["version"]==2
                if restart==2:assert ver!=header["siteVersion"]
            print("Geography pass",restart,len(local),"Janus sites")
            def view(region=""):
                return send("fleet_view",region=region)
            def group(region,name):
                hits=[r for r in view(region)["near"] if r["name"]==name]
                assert len(hits)==1,(region,name)
                return hits[0]
            owner=dict(hold="Ship/test",actor="Pilot/Test")
            if not restart:
                item=dict(**owner,holdVersion=0,region="Jarnell Outer Belt",system="Jarnell",
                          fieldId="belt-001",rock=1,expectedRemaining=1.,mineral="Olivine",
                          capacityTonnes=5.,surveyTonnes=8.,tonnes=4.,
                          catalogVersion=header["catalogVersion"],asteroidDay=header["asteroidDay"])
                send("mine_to_hold",403,False,id="untrusted-load",**item)
                for bad in (dict(rock=99999),dict(mineral="stim"),dict(tonnes=-1),dict(holdVersion=1),dict(region="Janek"),
                            dict(catalogVersion="stale"),dict(asteroidDay=0),dict(surveyTonnes=1.e12)):
                    send("mine_to_hold",400,id="invalid-load",**dict(item,**bad))
                assert send("mining_hold",**owner)["inventory"]["tonnes"]==0
                result=send("mine_to_hold",id="first-load",**item)
                assert result==send("mine_to_hold",id="first-load",**item)
                assert result["remaining"]==.5 and result["inventory"]["tonnes"]==4
                part=dict(item,expectedRemaining=.5,holdVersion=1)
                send("mine_to_hold",400,id="foreign-load",**dict(part,actor="Pilot/Other"))
                send("mine_to_hold",400,id="changed-ore",**dict(part,mineral="Gold"))
                second=send("mine_to_hold",id="second-load",**part)
                assert second["acceptedTonnes"]==1 and second["remaining"]==.375
                send("mine_to_hold",400,id="full",**dict(part,expectedRemaining=.375,holdVersion=2))
                assert read("Jarnell")["beltRemaining"]["belt-001"]["1"]==.375
                # Two independent regional requests contend for one rock. The
                # loser must read the winner's revision before continuing.
                peers=[dict(item,actor="Pilot/"+x,hold="Ship/"+x,rock=2) for x in ("East","West")]
                def compete(i):
                    try:
                        return send("mine_to_hold",id="pair-"+str(i),**peers[i])
                    except AssertionError as exc:
                        assert exc.args[0][1]==400
                def observe(_):
                    return read("Jarnell")["beltRemaining"]["belt-001"]["2"]
                with ThreadPoolExecutor(2) as pool:
                    receipts=list(pool.map(compete,range(2)))
                    assert sum(bool(r) for r in receipts)==1
                    assert list(pool.map(observe,range(2)))==[.5,.5]
                    retry=dict(peers[receipts.index(None)],expectedRemaining=.5,tonnes=3.)
                    claim=send("mine_to_hold",id="pair-retry",**retry)
                    assert claim["remaining"]==.125 and math.isclose(claim["radiusScale"],.5)
                    assert list(pool.map(observe,range(2)))==[.125,.125]
                print("Mining pair: two holds, one stale write rejected, 7 t loaded, 50% radius")
            if restart in (1,2):
                assert observe(0)==observe(1)==.125
                totals=[send("mining_hold",actor=peer["actor"],hold=peer["hold"])["inventory"]["tonnes"] for peer in peers]
                assert sorted(totals)==[3.,4.]
            if restart:
                assert send("mining_hold",**owner)["inventory"]==second["inventory"]
                assert send("mine_to_hold",id="second-load",**part)==second
                send("mining_hold",400,hold="Ship/test",actor="Pilot/Other")
                print("Atomic mining, partial capacity, wrong pilot, replay and restart passed")
            if not restart:
                field="belt-001"
                test=dict(fieldId=field,rock=0,expectedRemaining=1.,fraction=.875,
                          catalogVersion=header["catalogVersion"],asteroidDay=header["asteroidDay"],actor="Pilot/Test")
                def mine(name):
                    try:return send("extract_asteroid",id=name,**test)
                    except AssertionError as exc:assert exc.args[0][1]==400
                with ThreadPoolExecutor(2) as pool:
                    winners=list(filter(None,pool.map(mine,["ore-a","ore-b"])))
                assert len(winners)==1
                extraction=winners[0]
                assert math.isclose(extraction["radiusScale"],.5)
                cargo=dict(actor="Pilot/Test",extractionId=extraction["id"],cargoReceipt="hold-1",
                           acceptedMass=extraction["rawMass"],mineral=extraction["mineral"])
                send("redeem_ore",403,False,id="untrusted",**cargo)
                send("redeem_ore",400,id="forged",**dict(cargo,acceptedMass=1))
                send("redeem_ore",400,id="wrong-owner",**dict(cargo,actor="Pilot/Other"))
                award=send("redeem_ore",id="cargo",**cargo)
                send("fleet_view",403,False)
                assert group("Janek","Mentor")["fixed"] and group("Garden","Varkesh")["fixed"]
                escort=group("Jarnell","Orison")
                assert len(escort["hulls"])==4
                def order(action,version,receipt,status=200,**payload):
                    return send(action,status,formationId=escort["id"],version=version,id=receipt,**payload)
                start=escort["positionM"]
                goal=[start[0]+150,start[1],start[2]]
                route=order("fleet_order",0,"transit",order="transit",endM=goal,maxSpeedMps=200)
                assert route==order("fleet_order",0,"transit",order="transit",endM=goal,maxSpeedMps=200)
                a=view("Jarnell")
                local=next(r for r in a["near"] if r["id"]==escort["id"])
                t=local["depart"]
                fraction=min(1,(a["at"]-t)/(local["arrive"]-t))
                assert abs(local["positionM"][0]-start[0]-150*fraction**3*(10-15*fraction+6*fraction**2))<1e-6
                far=view()
                assert not far["near"] and not far["traffic"] and all("hulls" not in r for r in a["traffic"])
                print("Bytes galaxy/local",len(json.dumps(far)),len(json.dumps(a)))
                time.sleep(1.5)
                assert group("Jarnell","Orison")["positionM"]==goal
                order("fleet_order",1,"badgate",400,order="gate",destination="Janek")
                def race(w):
                    try:return order("handoff",1,"offer-"+w,region="Jarnell",worker=w)
                    except AssertionError as exc:
                        assert exc.args[0][1]==400
                with ThreadPoolExecutor(2) as pool:
                    offers=list(filter(None,pool.map(race,["alpha","beta"])))
                assert len(offers)==1
                worker=offers[0]["formation"]["worker"]
                order("accept_handoff",2,"wrong",400,worker="other")
                order("accept_handoff",2,"accept",worker=worker)
                order("fleet_order",3,"conflict",400,order="transit",endM=start,maxSpeedMps=100)
                manifest=escort["hulls"]
                one=next(iter(manifest))
                manifest[one].update(fuel=.5,damage=.2,ammo={"Mk7":13},cargo={"parts":8},repairs=.1)
                update=dict(worker=worker,positionM=goal,region="Jarnell",hulls=manifest)
                order("combat_checkpoint",3,"combat",**update)
            elif restart==1:
                assert award==send("redeem_ore",id="cargo",**cargo)
                send("redeem_ore",400,id="twice",**dict(cargo,cargoReceipt="hold-2"))
                assert math.isclose(read("Jarnell")["beltStatus"][field]["radiusScale"]["0"],.5)
                print("Concurrent extraction, ore receipts and restart passed")
                resumed=group("Jarnell","Orison")
                assert resumed["owner"]=="regional" and resumed["hulls"]==manifest
                order("return_fleet",3,"stale-return",400,**update)
                assert order("return_fleet",4,"back",**update)["formation"]["owner"]=="universe"
                assert order("return_fleet",4,"back",**update)["formation"]["version"]==5
            elif restart==3:
                renamed=read("Jarnell")
                belt=next(r["asteroidField"] for b in renamed["system"]["bodies"]
                          for r in b["regions"] if r["name"]=="Jarnell Test Belt")
                original=json.loads((Path(source)/"Galaxy/asteroid_fields.json").read_bytes())
                assert belt==original["Jarnell Outer Belt"]
                assert math.isclose(renamed["beltStatus"][field]["radiusScale"]["0"],.5)
                print("Region rename preserved seed, permanent field ID, ordered rocks and depletion")
                assert not view("Jarnell")["hulks"]
                assert group("Jarnell","Orison")["hulls"]==manifest
                assert order("salvage_hulk",11,"salvage",**claim)==collected
                print("Salvage, cleanup and replay after restart passed")
            else:
                assert group("Jarnell","Orison")["version"]==9
                assert group("Jarnell","Orison")["hulls"]==manifest
                print("Fleet restart and lease checks passed")
                assert len(view("Marak")["hulks"])+len(view("Xanthe")["hulks"])==13
                print("Losses persisted",wreck,dead)
            if restart==1:
                order("handoff",5,"handoff-loss",region="Jarnell",worker=worker)
                order("accept_handoff",6,"accept-loss",worker=worker)
                wreck,dead=list(manifest)[-2:]
                casualties=json.loads(json.dumps(manifest))
                casualties[wreck].update(status="hulk",damage=1,positionM=start,cargo={"parts":2})
                casualties[dead].update(damage=1,positionM=goal)
                combat=dict(update,hulls=casualties)
                result=order("combat_checkpoint",7,"lost",**combat)
                assert result==order("combat_checkpoint",7,"lost",**combat)
                assert result["losses"][dead]["status"]=="destroyed"
                order("return_fleet",8,"resurrect",400,**update)
                for lost in [dead,wreck]:del manifest[lost]
                order("return_fleet",8,"survivors",**update)
            if restart in (1,2):
                assert group("Jarnell","Orison")["hulls"]==manifest
                debris=view("Jarnell")["hulks"]
                assert len(debris)==1 and debris[0]["id"]==wreck and debris[0]["positionM"]==start
                assert debris[0]["cargo"]=={"parts":2}
            if restart==2:
                order("handoff",9,"salvage-offer",region="Jarnell",worker=worker)
                order("accept_handoff",10,"salvage-accept",worker=worker)
                claim=dict(region="Jarnell",worker=worker,wreckId=wreck,recipient=one,
                           positionM=start,acceptedCargo={"parts":2})
                send("salvage_hulk",403,False,**claim)
                for bad in (dict(worker="foreign"),dict(wreckId=dead),dict(recipient=dead),
                            dict(acceptedCargo={}),dict(positionM=[start[0]+2000,*start[1:]])):
                    order("salvage_hulk",11,"bad-salvage",400,**dict(claim,**bad))
                collected=order("salvage_hulk",11,"salvage",**claim)
                manifest[one]["cargo"]["parts"]+=2
                assert collected["formation"]["hulls"]==manifest
                order("salvage_hulk",12,"again",400,**claim)
                order("return_fleet",12,"salvage-back",**update)
                assert not view("Jarnell")["hulks"]
            request("/shutdown",{})
            assert proc.wait(timeout=20)==0
        finally:
            if proc.poll() is None:proc.terminate();proc.wait(timeout=15)


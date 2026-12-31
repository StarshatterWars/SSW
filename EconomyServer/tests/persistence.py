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
    for restart in range(3):
        if restart==2:
            # Change the display label, keeping the permanent facility key.
            f=data/"Production/facilities.json"
            rows=json.loads(f.read_bytes())
            rows[0]["FacilityType"]="Updated refinery"
            f.write_text(json.dumps(rows))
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
            request("/shutdown",{})
            assert proc.wait(timeout=20)==0
        finally:
            if proc.poll() is None:proc.terminate();proc.wait(timeout=15)


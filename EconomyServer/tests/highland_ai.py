"""Local WSL Campaign 2 exercise with dedicated NullRHI workers."""
from campaign_play import CampaignLink, Worker, adapter, api, join, root, start, titles, pkg
from pathlib import Path
import json, os, sys, time, uuid

def write(path,obj):
    tmp=path.with_suffix(".next")
    tmp.write_text(json.dumps(obj))
    tmp.replace(path)

def status(message):
    print(message,flush=True)
    write(root/"combat-display.json",dict(status=message))

def roster():
    os.umask(0o077)
    groups=[join("2",str(i)+uuid.uuid4().hex[:5],8) for i in range(4)]
    write(root/"test-sessions.json",[[[m.world,m.session] for m in g] for g in groups])
    status("32 AI pilots registered across four private runs. Awaiting combat worker.")
    while root.exists() and not (root/"end-exercise").exists():
        for g in groups:
            for m in g:
                m.request("state")
        time.sleep(20)

def sessions():
    return [[CampaignLink(adapter,*m) for m in group] for group in json.loads((root/"test-sessions.json").read_bytes())]

def setup():
    pkg.STAGE=Path.home()/".local/share/ssw/fractalverse/phase9-1231/LinuxServer"
    pkg.BINARY=pkg.ROOT/"Binaries/Linux/FractalVerse"
    return pkg.setup(root/uuid.uuid4().hex)

if __name__=="__main__":
    if root.parent!=Path("/tmp") or not root.name.startswith("campaign-lab-") or not (root/"data").is_dir():
        raise ValueError("disposable local lab required")
    if sys.argv[2]=="join":roster()

def fly(binary,d,trial,port=18951):
    folder=root/trial
    folder.mkdir()
    world=folder/"world"
    world.mkdir()
    write(world/"highland.json",d)
    worker=Worker(binary,adapter,folder,d["missionRegion"],port,("-SSWOfflineHighland","-HighlandSystem="+d["missionSystem"]))
    try:
        path=world/"highland-state.json"
        pkg.wait_for(path.exists,worker.proc,90)
        previous=None
        until=time.monotonic()+600
        with (folder/"flight.jsonl").open("w") as log:
            while time.monotonic()<until:
                if worker.proc.poll()!=None:raise RuntimeError("worker stopped")
                time.sleep(.3)
                try:frame=json.loads(path.read_bytes())
                except (FileNotFoundError,json.JSONDecodeError):continue
                if frame==previous:continue
                previous=frame
                print(json.dumps(frame),file=log,flush=True)
                yield frame
        raise TimeoutError(trial)
    finally:
        worker.stop()

catalog={}
for file in (pkg.DATA/"Campaigns/02/Story").glob("*.json"):
    data=json.loads(file.read_bytes())
    catalog[str(data["id"])]=data

if __name__=="__main__" and sys.argv[2]=="check":
    binary=setup()
    trial="probe"+uuid.uuid4().hex[:6]
    print(trial)
    for i,f in enumerate(fly(binary,catalog['2203'],trial)):
        if i%5==0:print(i,f["time"],f["shots"],f["hits"],f["missiles"],[(s["flight"],s["ai"],int(s["speed"]),int(s["integrity"])) for s in f["ships"]])
        if i>=100:break

from concurrent.futures import ThreadPoolExecutor
from threading import Lock
from contextlib import closing
lock=Lock()
progress={}
archive=pkg.ROOT/"Saved/Highland"/root.name
def update(n,msg):
    with lock:
        progress[n]=msg
        status("32 registered / "+" | ".join(f"Run {i+1}: {progress[i]}" for i in sorted(progress)))

def flight(n,team,binary,key,d):
    pilot=next(e for e in d["element"] if e["player"])
    planes=[f"{pilot['design']}-{i}" for i in range(pilot["count"])]
    link=team[0]
    active=link.request("state")["campaign"].get("sortie")
    if active:
        assert active["missionId"]==key
        attempt=active["attemptId"]
    else:attempt=start(link,key,planes)
    trial=f"run{n+1}-{key.replace(' ','_')}-{uuid.uuid4().hex[:5]}"
    label=d["missionName"]
    update(n,label+" loading")
    expected=sum(e["count"] for e in d["element"] if e["iFFCode"]==2)
    wards={i["objectiveName"] for i in pilot["instruction"] if i["action"]=="Defend"}
    seen=set()
    dead=set()
    started=False
    success=False
    reason="timeout"
    archive.mkdir(parents=True,exist_ok=True)
    with closing(fly(binary,d,trial,18951+n)) as stream:
        for i,frame in enumerate(stream):
            ships=frame["ships"]
            if any(s["flight"]==pilot["name"] and s["ai"] and s["speed"]>1 for s in ships):started=True
            for s in ships:
                if s["side"]==2:
                    seen.add(s["id"])
                    if not s["alive"]:dead.add(s["id"])
            if i%10==0:
                update(n,f"{label} / {frame['shots']} shots / {frame['missiles']} missiles / {len(dead)} down")
            if i<2:continue
            friendly={s["flight"] for s in ships if s["side"]==1 and s["alive"]}
            if not wards.issubset(friendly):
                reason="protected ship lost"
                break
            if key=="2206":
                success=started and frame.get("relaySteps")==3
            elif expected and started and len(seen)>=expected and not any(s["side"]==2 and s["alive"] for s in ships):
                success=seen==dead or frame.get("enemyLost",0)>=len(seen)
            if success:
                reason="objectives met"
                break
            if pilot["name"] not in friendly:
                reason="flight lost"
                break
    import shutil
    shutil.copyfile(root/trial/"flight.jsonl",archive/(trial+".jsonl"))
    update(n,label+" / "+reason)
    if not success:
        write(archive/(trial+".json"),dict(mission=key,outcome=reason,shots=frame["shots"],missiles=frame["missiles"]))
        raise Defeat(reason)
    events=[dict(type="primary",id=label,status="complete")]
    if key.startswith("Minefield "):events=[dict(type="minefield",region="Trellis",name=key,remaining=0)]
    if key=="Udel":events=[dict(type="loss",id="Dantari/805")]
    result=link.debrief(attempt,events)
    assert result["attemptId"]==attempt
    write(archive/(trial+".json"),dict(mission=key,outcome=reason,shots=frame["shots"],hits=frame["hits"],missiles=frame["missiles"],seen=len(seen),dead=len(dead),losses=frame.get("losses",[])))

def blockade(name):
    # Dynamic Trellis operations use the local strike geometry and the OOB target.
    import copy
    oob=json.loads((pkg.DATA/"Campaigns/OOB/Dantari.json").read_bytes())
    unit,= [u for g in oob if g["Region"]=="Trellis" for u in g.get("Unit",[]) if u["UnitName"]==name]
    d=copy.deepcopy(catalog["2204"])
    wing,_,target=d["element"]
    target.update(name=name,design=unit["UnitDesign"],count=unit["UnitCount"],instruction=[],roleName="PATROL")
    order=wing["instruction"][1]
    order.update(orderName="strike",action="Strike",objectiveName=name)
    wing.update(instruction=[order],roleName="STRIKE")
    wing["navpoint"][0]["objectiveLocation"]=target["location"].copy()
    d.update(element=[wing,target],missionName="Trellis / "+name,wardName="",targetName=name,event=[],id=0)
    return d

class Defeat(RuntimeError):pass

def withdraw(team):
    # An unsuccessful sortie must not advance the shared campaign.
    with lock:
        state=team[0].request("state")["campaign"]
        if not state.get("sortie"):return
        for m in team:m.request("leave")
        for m,p in zip(team,state["members"],strict=True):
            m.session=api("join",p,worldId=m.world)["session"]
        write(root/"test-sessions.json",[[[m.world,m.session] for m in g] for g in teams])
        check=team[0].request("state")["campaign"]
        assert not check.get("sortie") and check["missions"]==state["missions"]

def maintain():
    while not (root/"stop-retries").exists():
        with lock:
            for team in teams:
                for m in team:m.request("state")
        time.sleep(25)

def campaign(n,team,binary):
    try:
        order=list(titles["missionOrder"]["2"])
        index=order.index("2204")
        order[index:index]=["Minefield "+x for x in "ABCDE"]+["Udel"]
        for key in order:
            state=team[0].request("state")["campaign"]
            if any(m["missionId"]==key for m in state["missions"]):continue
            d=catalog[key] if key in catalog else blockade(key)
            for retry in range(3):
                try:
                    flight(n,team,binary,key,d)
                    break
                except Defeat:
                    withdraw(team)
                    if retry==2:raise
        final=team[0].request("state")
        assert not final.get("nextStory")
        assert len({p for m in final["campaign"]["missions"] for p in m["crew"]})==8
        update(n,"Story complete")
    except Exception as err:
        import traceback
        traceback.print_exc()
        update(n,"Stopped / "+str(err))
        raise

if __name__=="__main__" and sys.argv[2]=="run":
    binary=(root/sys.argv[3]/"StarshatterWars/Binaries/Linux/FractalVerse") if len(sys.argv)>3 and uuid.UUID(sys.argv[3]).hex==sys.argv[3] else setup()
    from threading import Thread
    teams=sessions()
    if "withdraw" in sys.argv:
        for g in teams:withdraw(g)
    Thread(target=maintain,daemon=True).start()
    with ThreadPoolExecutor(4) as pool:
        tasks=[pool.submit(campaign,n,g,binary) for n,g in enumerate(teams)]
        for t in tasks:t.result()
    (root/"end-exercise").touch()

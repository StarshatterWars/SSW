"""Run under WSL from the SSW checkout. Only disposable loopback worlds."""
from contextlib import contextmanager, ExitStack
from pathlib import Path
import hashlib
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import uuid
from timeline_audit import running

ROOT = Path.cwd()
DATA = ROOT/"Content/GameData"
FIXTURE = ROOT/"Saved/Automation/EconomyWireFixture.json"
STAGE = ROOT/"Saved/PairCook/Stage/LinuxServer"
BINARY = STAGE/"StarshatterWars/Binaries/Linux/FractalVerse"


def wait_for(predicate, process, seconds=120):
    until = time.monotonic()+seconds
    while time.monotonic()<until:
        if process.poll() is not None:
            raise RuntimeError(f"Server exited {process.returncode}")
        if predicate():
            return
        time.sleep(.25)
    raise TimeoutError("Server readiness timeout")


def setup(work):
    for folder in ("Engine","StarshatterWars/Content"):
        path=work/folder
        path.parent.mkdir(exist_ok=True,parents=True)
        path.symlink_to(STAGE/folder)
    binary=work/"StarshatterWars/Binaries/Linux/FractalVerse"
    binary.parent.mkdir(parents=True)
    for src in [BINARY,*(STAGE/"StarshatterWars/Binaries/Linux").glob("*.so")]:
        shutil.copyfile(src,binary.parent/src.name)
    binary.chmod(0o700)
    def sha(path):
        with path.open("rb") as f:
            return hashlib.file_digest(f,"sha256").hexdigest()
    assert sha(binary)==sha(ROOT/"Binaries/Linux/FractalVerse")
    print("Linux packaged binary",sha(binary),flush=True)
    return binary


@contextmanager
def worker(binary,folder,adapter,out,name,port,options,instance=None,seconds=500):
    folder.mkdir(exist_ok=True)
    instance=instance or str(uuid.uuid4())
    log=out/(name+".log")
    with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as check:
        check.bind(("127.0.0.1",port))
    args=[binary,"/Game/Maps/Transition?game=/Script/StarshatterWars.FractalVerseGameMode",
          "-server","-SSWFractalVerseServer","-MULTIHOME=127.0.0.1",f"-port={port}",
          "-unattended","-nosound","-NullRHI","-SSWLogging",f"-abslog={log}",
          f"-UserDir={folder}/user",f"-FractalVerseSaveDir={folder}/world",
          "-NoEOS","-NoSteam","-NoAnalytics",f"-SSWServicesConfig={adapter}/services.json",
          f"-SSWEconomyStateDir={adapter}","-ini:Engine:[OnlineSubsystem]:DefaultPlatformService=NULL",
          "-ini:Engine:[OnlineSubsystemEOS]:bEnabled=false",f"-FractalVerseInstance={instance}",
          f"-FractalVerseTestSeconds={seconds}",*options]
    with (out/(name+".stdout")).open("wb") as console:
        p=subprocess.Popen(args,cwd=binary.parent,stdout=console,stderr=subprocess.STDOUT,
                           env=dict(os.environ,LOCALAPPDATA=str(folder/"local")))
        try:
            def ready():
                return log.exists() and f"NetDriver listening on port {port}" in log.read_text(errors="replace")
            wait_for(ready,p)
            print(name,"listening",port,"pid",p.pid,flush=True)
            yield p
        finally:
            if p.poll() is None:
                for status in folder.rglob("status.json"):
                    if json.loads(status.read_bytes()).get("instance")==instance:
                        status.with_name("shutdown.request").write_text(instance)
                try:
                    p.wait(timeout=12)
                except subprocess.TimeoutExpired:
                    p.terminate()
                    p.wait(timeout=20)


def bootstrap(call,state):
    call("/v1/commands",dict(action="bootstrap_npc",format="SSW-UE-NPC-1",
        sourceId="audit",handoffId="packaged",snapshot=json.loads(FIXTURE.read_bytes())))
    world=call("/v1/universe")["worldId"]
    (state/"fixture.world").write_text(world)
    (state/"services.json").write_text(json.dumps(dict(schema=1,revision=1,
        economy=dict(endpoint=call.endpoint,autoStartLocal=False))))
    return world


def get_group(call,world):
    view=call("/v1/commands",dict(action="fleet_view",worldId=world,region="Jarnell"),regional=True)
    row,=[f for f in view["near"] if f["name"]=="Orison"]
    return row,[h for h in view["hulks"] if h["formationId"]==row["id"]]


def main(service,out,managed=False):
    out.mkdir(parents=True)
    with tempfile.TemporaryDirectory() as tmp:
        work=Path(tmp)
        state=work/"adapter"
        state.mkdir()
        binary=setup(work)
        with running(service,DATA,state) as call, ExitStack() as stack:
            world=bootstrap(call,state)
            start,wrecks=get_group(call,world)
            assert start["owner"]=="universe" and len(start["hulls"])==4 and not wrecks
            if managed:
                sys.path.insert(0,str(ROOT/"Tools/FractalVerse"))
                from region_pool import Pool, Universe, tick, publish

                class ProbePool(Pool):
                    def options(self,region):
                        if region!="Jarnell":
                            return ()
                        name="standby" if (state/"primary.result").exists() else "primary"
                        return ("-SSWOfflineFleet","-SSWProbeWorker="+name,"-FractalVerseTestSeconds=500")

                universe=Universe(state)
                pool=ProbePool(binary,state,work/"pool",world,capacity=2,grace=4)
                stack.callback(pool.close)
                def demand(*regions):
                    publish(pool.root/"demand.json",dict(worldId=world,regions=regions))
                def until(check,timeout=120):
                    deadline=time.monotonic()+timeout
                    while time.monotonic()<deadline:
                        routes=tick(pool,universe)
                        if check(routes):
                            return
                        time.sleep(.5)
                    raise TimeoutError(str([(k,w.proc.poll(),w.heartbeat()) for k,w in pool.workers.items()]))
                def capture(name,w):
                    shutil.copyfile(w.log,out/(name+".log"))
                demand()
                assert not tick(pool,universe) and not pool.workers
                demand("Janek","Jarnell","Jarnell")
                until(lambda routes:len(routes)==2)
                other=pool.workers["Janek"]
                assert other.port!=pool.workers["Jarnell"].port
                demand("Jarnell","Jarnell")
                until(lambda routes:"Janek" not in pool.workers and "Jarnell" in routes,30)
                assert other.proc.returncode==0
                print("PASS independent Janek retirement with Jarnell still serving",flush=True)
                until(lambda routes: "Jarnell" in routes)
                primary=pool.workers["Jarnell"]
                a=primary.proc
                assert len(pool.workers)==1 and tick(pool,universe)["Jarnell"]["instance"]==primary.instance
                print("1 PASS duplicate demand started one assigned worker",flush=True)
            else:
                a,b=[stack.enter_context(worker(binary,work/name,state,out,name,port,
                     ["-SSWOfflineFleet","-SSWProbeWorker="+name]))
                     for name,port in [("primary",17884),("standby",17885)]]
                assert a.pid!=b.pid and a.poll() is None and b.poll() is None
                print("1 PASS two concurrent packaged workers, one universe",world,flush=True)
            def execute(name,p):
                (state/(name+".go")).touch()
                result=state/(name+".result")
                wait_for(lambda:result.exists() and result.stat().st_size,p)
                assert result.read_bytes()==b"pass",name
            execute("primary",a)
            row,wrecks=get_group(call,world)
            assert row["owner"]=="regional" and row["worker"]=="primary"
            assert row["version"]==start["version"]+3
            assert len(wrecks)==1 and wrecks[0]["name"]=="Northwake"
            assert {v["name"] for v in row["hulls"].values()}=={"Orison","Halberd"}
            damaged,=[k for k,v in row["hulls"].items() if v["name"]=="Halberd"]
            assert 0<row["hulls"][damaged]["damage"]<1
            assert row["hulls"][damaged]["ammo"]=={"Mk7":9}
            assert abs(row["hulls"][damaged]["fuel"]-.41)<1e-6
            print("2 PASS accepted, hit, checkpoint and replay",row["version"],flush=True)
            a.kill()
            assert a.wait(timeout=15)==-9
            if managed:
                capture("primary",primary)
                until(lambda routes:"Jarnell" in routes)
                replacement=pool.workers["Jarnell"]
                b=replacement.proc
                assert primary.instance!=replacement.instance and a.pid!=b.pid
                demand()
                for _ in range(7):
                    assert not tick(pool,universe)
                    time.sleep(1)
                assert replacement.retiring is None and b.poll() is None and universe.leased("Jarnell")
                print("PASS lease prevented idle retirement",flush=True)
            def reject(action,owner,group,**kw):
                call("/v1/commands",dict(action=action,worldId=world,formationId=row["id"],
                     version=group["version"],region="Jarnell",id=str(uuid.uuid4()),
                     worker=owner,**kw),400,regional=True)
            reject("handoff","standby",row,recover=True)
            print("Primary killed, premature takeover rejected. Waiting for actual lease expiry.",flush=True)
            lease_deadline=time.monotonic()+135
            while time.time()<row["expires"]+.5:
                assert b.poll() is None and time.monotonic()<lease_deadline
                if managed:
                    assert not tick(pool,universe) and replacement.retiring is None
                time.sleep(1)
            execute("standby",b)
            end,after=get_group(call,world)
            assert end["owner"]=="universe" and end["version"]==row["version"]+3
            assert set(end["hulls"])==set(row["hulls"]) and after==wrecks
            for key in ("ammo","fuel","cargo","repairs"):
                assert end["hulls"][damaged][key]==row["hulls"][damaged][key]
            assert row["hulls"][damaged]["damage"]<end["hulls"][damaged]["damage"]<1
            reject("return_fleet","primary",row,hulls=row["hulls"],positionM=row["positionM"])
            assert get_group(call,world)==(end,after)
            print("3 PASS recovered existing damage, returned survivors, rejected stale owner",flush=True)
            if managed:
                until(lambda routes:not pool.workers,30)
                capture("standby",replacement)
                assert b.returncode==0 and "Idle region saved and retired" in replacement.log.read_text(errors="replace")
                assert json.loads(pool.routes.read_bytes())=={}
                print("PASS idle worker saved, exited and released route",flush=True)
        with running(service,DATA,state) as call:
            assert call("/v1/universe")["worldId"]==world
            assert get_group(call,world)==(end,after)
        for name in ("primary","standby"):
            lines=(out/(name+".log")).read_text(errors="replace").splitlines()
            assert not [l for l in lines if ": Error:" in l or "Fatal error:" in l],name
        (out/"recovery.json").write_text(json.dumps(dict(start=start,checkpoint=row,returned=end,hulks=after),indent=2))
        print("PASS restart preserved the formation and wreck",flush=True)


if __name__=="__main__":
    if not __debug__: raise RuntimeError("Assertions required")
    managed="--managed" in sys.argv
    if managed:
        sys.argv.remove("--managed")
        STAGE=Path(os.environ["SSW_REGION_STAGE"]).resolve()
        BINARY=ROOT/"Binaries/Linux/FractalVerse"
    main(*[Path(s).resolve() for s in sys.argv[1:]],managed=managed)

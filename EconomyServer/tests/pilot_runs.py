"""WSL side of the sequential split-system restart and capacity checks."""
from packaged_fleet import DATA, bootstrap, running, setup, worker
from pathlib import Path
import json
import os
import re
import sys
import tempfile
import shutil
from contextlib import contextmanager
import time
import uuid


@contextmanager
def local_logs(work,out,name):
    # Keep live server log writes off the WSL /mnt transport. Preserve
    # diagnostics even when the worker exits before reaching capacity.
    try:
        yield work
    finally:
        for suffix in (".log",".stdout"):
            src=work/(name+suffix)
            if src.exists():
                shutil.copyfile(src,out/src.name)


def run(service,out,count,combat=False,single=False,patrol=False,fleet=False):
    if combat and count!=64: raise ValueError("Combat requires 64 seats")
    assert count in (2,4,64)
    pvp=count==4
    if pvp:
        assert not (combat or patrol or fleet)
        single=True
    out.mkdir(parents=True)
    with tempfile.TemporaryDirectory() as tmp:
        work=Path(tmp)
        binary=setup(work)
        state=work/"adapter"
        state.mkdir()
        pilots=work/"pilots"
        instance=str(uuid.uuid4())
        for i in range(1,3 if count==2 else 2):
            name=f"run{i}"
            with running(service,DATA,state) as call:
                if i==1:
                    world=bootstrap(call,state)
                else:
                    assert call("/v1/universe")["worldId"]==world
                    config=state/"services.json"
                    settings=json.loads(config.read_bytes())
                    settings["economy"]["endpoint"]=call.endpoint
                    config.write_text(json.dumps(settings))
                samples=[]
                with local_logs(work,out,name) as logs, worker(binary,pilots,state,logs,name,17883,
                    ["-SSWOfflinePair",f"-SSWOfflineSeats={count}"]+(["-SSWOfflineDuel"] if pvp else [])+([] if single else ["-SSWOfflineSplit"])+(["-SSWOfflineCombat"] if combat else [])+(["-SSWOfflinePatrolRange"] if patrol else [])+(["-SSWOfflineCVBG"] if fleet else []),instance,720) as p:
                    ready=out/(name+".ready")
                    pending=ready.with_suffix(".pending")
                    pending.write_text(str(count))
                    if fleet: (out/(name+".fleet")).touch()
                    if single: (out/(name+".single")).touch()
                    if combat: (out/(name+".combat")).touch()
                    if pvp: (out/(name+".pvp")).touch()
                    pending.replace(ready)
                    # Optional WSL main-thread trace. Buffer on the Linux side to
                    # keep disk and Windows file sharing off the sample path.
                    schedule=[]
                    trace=os.getenv("SSW_SCHED_TRACE")=="1"
                    sched=Path(f"/proc/{p.pid}/schedstat")
                    until=time.monotonic()+680
                    while not (out/(name+".stop")).exists():
                        assert p.poll() is None and time.monotonic()<until
                        for status in pilots.rglob("status.json"):
                            s=json.loads(status.read_bytes())
                            if s["processId"]!=p.pid: continue
                            proc=Path(f"/proc/{p.pid}")
                            cpu=(proc/"stat").read_text().split()
                            rss=int(re.search(r"VmRSS:\s+(\d+)",(proc/"status").read_text())[1])
                            samples.append([time.time(),s["connectedClients"],s["revision"],
                                rss,(int(cpu[13])+int(cpu[14]))/os.sysconf("SC_CLK_TCK")])
                        if trace:
                            end=time.monotonic()+.5
                            while time.monotonic()<end:
                                cpu_ns,wait_ns,_=map(int,sched.read_bytes().split())
                                schedule.append((time.time(),cpu_ns,wait_ns))
                                time.sleep(.005)
                        else:
                            time.sleep(.5)
                if schedule:
                    (out/(name+".sched.json")).write_text(json.dumps(schedule))
                (out/(name+".samples.json")).write_text(json.dumps(samples))
                log=(out/(name+".log")).read_text(errors="replace")
                ids=re.findall(r"Provisioned server hull (\S+) object=",log)
                print(name,"peak clients",max((r[1] for r in samples),default=0),
                      "hulls",len(set(ids)),"exit",p.returncode,flush=True)
                assert p.returncode==0 and ": Error:" not in log and "Fatal error:" not in log
                assert len(set(ids))==count and max(r[1] for r in samples)==count
                if combat:
                    assert set(re.findall(r"\[RangeStart\] region=(\w+)",log))==({"Janek"} if single else {"Janek","Trellis"}),"Missing range defenders"
                if pvp:
                    paired=re.findall(r"\[DuelSeat\] hull=(\d+) side=(\d+) target=(\d+) region=Janek",log)
                    teams={a:b for a,b,c in paired}
                    assert len(teams)==4 and sorted(teams.values())==["1","1","2","2"],paired
                    assert len(paired)==4 and all(c in teams and teams[c]!=b for a,b,c in paired),paired
                    for kind in ("bolt","missile"):
                        sources=set(re.findall(r"\[DuelShot\] hull=(\d+) kind="+kind,log))
                        assert sources==set(teams),(kind,sources)
                    assert "[DuelDamage]" in log and "[RangeStart]" not in log
                if fleet:
                    moved=set(re.findall(r"\[ScreenMotion\] ship=(\S+)",log))
                    assert moved=={"Orion","Courageous","Asher","Shaw","Wardstone"},moved
                uid,revision=re.search(r"Server world ready: (\w+) revision (\d+)",log).groups()
                seats=re.findall(r"\[PairSeat\] (OfflineSeat\d+)",log)
                assert len(seats)==len(ids)==count and len(set(seats))==count
                if i==1:
                    original=dict(zip(seats,ids))
                    first_uid=uid
                else:
                    assert dict(zip(seats,ids))==original and uid==first_uid and int(revision)>0
        print("PASS",count,"pilots",flush=True)


if __name__=="__main__":
    if not __debug__: raise RuntimeError("Assertions required")
    if sys.argv[4:] not in ([],["--combat"],["--combat","--single"],["--combat","--single","--patrol"],["--combat","--single","--fleet"]): raise SystemExit("Expected optional --combat [--single [--patrol|--fleet]]")
    run(Path(sys.argv[1]).resolve(),Path(sys.argv[2]).resolve(),int(sys.argv[3]),combat="--combat" in sys.argv,single="--single" in sys.argv,patrol="--patrol" in sys.argv,fleet="--fleet" in sys.argv)

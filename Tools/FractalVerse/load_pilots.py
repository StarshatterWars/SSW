"""Windows QA launcher pilots for EconomyServer/tests/pilot_runs.py."""
import ctypes
import itertools
import json
import math
import os
from pathlib import Path
import queue
import random
import re
import socket
import subprocess
import sys
import threading
import time
import psutil
from pair_flight import ROOT, read_responses, relay, rows, summarize


def commit_available():
    # PERFORMANCE_INFORMATION begins with a DWORD size and native-width page counters.
    class PerformanceInfo(ctypes.Structure):
        _fields_=[("size",ctypes.c_ulong),("used",ctypes.c_size_t),("limit",ctypes.c_size_t),
                  ("other",ctypes.c_size_t*7),("page",ctypes.c_size_t),("counts",ctypes.c_ulong*3)]
    info=PerformanceInfo()
    if not ctypes.windll.psapi.GetPerformanceInfo(ctypes.byref(info),ctypes.sizeof(info)):
        raise ctypes.WinError()
    return (info.limit-info.used)*info.page


def run(out,name,count,stress=False):
    profile=dict(loss=.10,delay_range=(.210,.290)) if stress else dict(loss=.05,delay_range=(.080,.160))
    ready=out/(name+".ready")
    until=time.monotonic()+150
    while not ready.exists() or not ready.stat().st_size:
        if time.monotonic()>until: raise TimeoutError("No WSL worker")
        time.sleep(.5)
    assert int(ready.read_text())==count
    combat=(out/(name+".combat")).exists()
    pvp=(out/(name+".pvp")).exists()
    assert pvp==(count==4)
    (out/(name+".profile.json")).write_text(json.dumps(profile))
    launcher=ROOT/"Saved/FleetLauncher/StarshatterWarsLauncher.exe"
    stage=ROOT/"Saved/PairCook/ClientStage/Windows"
    children=[]
    folders=[]
    impaired=threading.Event()
    done=threading.Event()
    inbox=queue.Queue()
    stats={}
    traffic=dict(up=0,down=0,peakRelayQueue=0)
    report={}
    with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as sock:
        sock.bind(("127.0.0.1",17883))
        sock.setsockopt(socket.SOL_SOCKET,socket.SO_RCVBUF,2**21)
        sock.setblocking(False)
        bridge=subprocess.Popen(["wsl.exe","-d","Ubuntu","--exec","python3","-I","loopback.py"],
                                  cwd=Path(__file__).parent,stdin=subprocess.PIPE,stdout=subprocess.PIPE)
        threading.Thread(target=read_responses,args=(bridge.stdout,inbox),daemon=True).start()
        def pump():
            rng=random.Random(947)
            seq=itertools.count()
            backlog=[]
            while not done.is_set():
                relay(sock,bridge,inbox,rng,seq,backlog,stats,impaired.is_set(),traffic,**profile)
                time.sleep(.001)
        thread=threading.Thread(target=pump,daemon=True)
        thread.start()

        def check():
            if not thread.is_alive() or bridge.poll() is not None: raise RuntimeError("relay stopped")
            for i,p in enumerate(children):
                if p.poll() is not None: raise RuntimeError(f"pilot {i+1} exited {p.returncode}")
            if min(psutil.virtual_memory().available,commit_available())<7*2**30: raise MemoryError("7 GiB reserve reached")

        try:
            for first in range(0,count,6):
                for i in range(first,min(first+6,count)):
                    check()
                    folder=out/name/f"p{i+1:02}"
                    folders.append(folder)
                    children.append(subprocess.Popen([launcher,"--verify-universe","pair",folder,stage],
                        cwd=ROOT,env=dict(os.environ,SSW_QA_LOAD="1",SSW_QA_COMBAT="1" if combat else "0",SSW_QA_DUEL="1" if pvp else "0")))
                    time.sleep(.25)
                until=time.monotonic()+90
                while True:
                    check()
                    if all(len(rows(f)[0])>=5 for f in folders[first:]): break
                    if time.monotonic()>until: raise TimeoutError(f"batch {first+1} failed")
                    time.sleep(.5)
                mem=psutil.Process(int((folders[-1]/"client.pid").read_text())).memory_info().private
                print(name,len(children),"flying, available GiB",round(psutil.virtual_memory().available/2**30,1),
                      "last client MiB",round(mem/2**20),flush=True)

            phases=[("clean",12)]
            if count==64: phases.extend([("loss",30),("recovery",12)])
            for phase,seconds in phases:
                before=traffic.copy()
                start=time.time()
                if phase=="loss": impaired.set()
                else: impaired.clear()
                while time.time()-start<seconds:
                    check()
                    time.sleep(.25)
                report[phase]=[start,time.time()]
                with (out/(name+".traffic.jsonl")).open("a") as stream:
                    stream.write(json.dumps(dict(phase=phase,up=traffic["up"]-before["up"],
                        down=traffic["down"]-before["down"],peakQueue=traffic["peakRelayQueue"]))+"\n")
                print(name,"payload bytes up/down",traffic["up"]-before["up"],traffic["down"]-before["down"],
                      "peak scheduled packets",traffic["peakRelayQueue"],flush=True)
                print(name,phase,"ended",flush=True)
        finally:
            done.set()
            thread.join(3)
            for p in children:
                if p.poll() is None:
                    for c in psutil.Process(p.pid).children():
                        if c.name().lower()=="starshatterwars.exe": c.terminate()
            bridge.stdin.close()
            bridge.wait(timeout=15)
            for p in children: p.wait(timeout=30)
            (out/(name+".stop")).touch()
        return report,stats,folders


def analyze(out,name,count,windows,stats,folders):
    from datetime import datetime,timezone
    report=dict(windows=windows,packets=stats,pilots=[])
    for f in folders:
        log=(f/"client.log").read_text(errors="replace")
        assert ": Error:" not in log and "Fatal error:" not in log,f
        marks=re.findall(r"\[LoadFlight\] region=(\S+) hull=(\d+) visible=(\d+)",log)
        assert marks,f
        regions={m[0] for m in marks}
        assert len(regions)==1,regions
        pilot=dict(region=regions.pop(),visible=int(marks[-1][2]),
                   sampledFrameMs=[round(1000*float(v),2) for v in re.findall(r"\[LoadFlight\].*? dt=([0-9.]+)",log)])
        if count==4 or (out/(name+".combat")).exists():
            observations=re.findall(r"\[RangeClient\] volleys=(\d+) shots=(\d+) guided=(\d+)",log)
            pilot["combat"]=dict(volleys=max((int(a) for a,b,c in observations),default=0),
                peak=max((int(b) for a,b,c in observations),default=0),guided=any(c=="1" for a,b,c in observations))
        flights=rows(f)[0]
        for label,point in (("first",flights[0]),("last",flights[-1])):
            pilot[label]=[float(point[k]) for k in "XYZ"]
        times=[datetime.strptime(line[1:24],"%Y.%m.%d-%H.%M.%S:%f").replace(tzinfo=timezone.utc).timestamp()
               for line in log.splitlines() if "[PairFlight]" in line and " pos=" in line]
        assert len(times)==len(flights)
        for phase,(a,b) in windows.items():
            sample=[r for t,r in zip(times,flights) if a+.5<t<b-.25]
            assert len(sample)>2,(f,phase,times[-1],a,b)
            pilot[phase]=summarize((sample,[]),"")
            pilot[phase].pop("movingPeerUpdates")
        report["pilots"].append(pilot)
    (out/(name+".json")).write_text(json.dumps(report,indent=2))
    if name=="run2":
        prior=json.loads((out/"run1.json").read_bytes())["pilots"]
        for pilot in report["pilots"]:
            prev,=[item for item in prior if item["region"]==pilot["region"]]
            gap=math.dist(prev["last"],pilot["first"])
            travelled=math.dist(prev["first"],prev["last"])
            print(pilot["region"],"travelled",round(travelled,2),"restart gap",round(gap,2),flush=True)
            assert travelled>50 and gap<travelled*.5
    single=(out/(name+".single")).exists()
    for region in (("Janek",) if single else ("Janek","Trellis")):
        group=[p for p in report["pilots"] if p["region"]==region]
        assert len(group)==(count if single else count//2),(region,len(group))
    assert len({p["clean"]["hull"] for p in report["pilots"]})==count
    for p in report["pilots"]:
        for phase in windows:
            row=p[phase]
            assert row["hull"]==p["clean"]["hull"] and not row["ackRegressions"],p
            assert row["ackEnd"]>row["ackStart"]+10 and row["predicted"]>10 and row["peakSpeed"]>1,p
    if count==64:
        assert len(stats)==128 and all(d>0 for n,d in stats.values())
    if count==4 or (out/(name+".combat")).exists():
        assert all(p["combat"]["volleys"]>0 and p["combat"]["guided"] for p in report["pilots"]), "Missing missile traffic"
        if count==4:
            assert all(p["visible"]==4 for p in report["pilots"])
            print(name,"4 PvP cockpits verified",flush=True)
        else:
            print(name,"Client checks passed. Verify server combat with flight_metrics.py",flush=True)
    else:
        print(name,"PASS",count,"pilots",flush=True)


if __name__=="__main__":
    if not __debug__: raise RuntimeError("Assertions required")
    out=Path(sys.argv[1]).resolve()
    count=int(sys.argv[2])
    assert count in (2,4,64)
    if sys.argv[3:] and (sys.argv[3:]!=["--stress"] or count!=64):
        raise SystemExit("Only 64-pilot runs support --stress")
    for name in (["run1","run2"] if count==2 else ["run1"]):
        result=run(out,name,count,stress="--stress" in sys.argv)
        (out/(name+".windows.json")).write_text(json.dumps(result[:2]))
        analyze(out,name,count,*result)

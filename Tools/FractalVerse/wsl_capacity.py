"""Serially ramp isolated Windows packaged guests via the development launcher."""
import subprocess,time,sys,json,psutil
from pathlib import Path
root=Path(__file__).resolve().parents[2]
run=root/"Saved"/"fvcheck"/time.strftime("load-%Y%m%d-%H%M%S")
run.mkdir(parents=True)
print(run,flush=True)
world=Path(sys.argv[1])
launcher=root/"Saved"/"FVProbe"/"StarshatterWarsLauncher.exe"
owned=[]
events=[]
def record(msg):
    events.append(dict(time=time.time(),event=msg))
    print(msg,flush=True)
    (run/"report.json").write_text(json.dumps(events,indent=2))
def status():
    return json.loads((world/"status.json").read_text(encoding="utf-8-sig"))
def guard():
    if psutil.virtual_memory().available<12*1024**3: raise RuntimeError("Stopped before paging")
    if any(not p.is_running() for p in owned): raise RuntimeError("A client exited")
    if psutil.cpu_percent(interval=.3)>93 and psutil.cpu_percent(interval=3)>93: raise RuntimeError("CPU saturated")
def confirmations(path):
    return (path/"client.log").read_bytes().count(b"[FractalVerseClient] Confirmed revision") if (path/"client.log").exists() else 0
try:
    initial=status()
    assert initial["connectedClients"]==0 and initial["maximumClients"]==64
    paths=[]
    for i in range(1,65):
        guard()
        path=run/str(i)
        paths.append(path)
        exe=subprocess.Popen([launcher,"--verify-universe","guest",path,sys.argv[2]],cwd=root)
        deadline=time.monotonic()+100
        while time.monotonic()<deadline:
            if exe.poll()!=None: raise RuntimeError(f"launcher {i} exited {exe.returncode}")
            if len(owned)<i and (path/"client.pid").exists():
                pid=(path/"client.pid").read_text().strip()
                if pid:
                    p=psutil.Process(int(pid))
                    assert p.ppid()==exe.pid and p.name().lower()=="starshatterwars.exe"
                    owned.append(p)
            st=status()
            if st["instance"]!=initial["instance"]: raise RuntimeError("server restarted")
            if st["connectedClients"]==i and confirmations(path)>=2: break
            time.sleep(.75)
        else: raise RuntimeError(f"timeout client {i}, server count {st['connectedClients']}")
        record(dict(clients=i,revision=st["revision"],freeGB=round(psutil.virtual_memory().available/1e9,2),privateMB=owned[-1].memory_info().private//1000000))
    before=list(map(confirmations,paths))
    for _ in range(30):
        guard()
        st=status()
        if st["connectedClients"]!=64 or len(st["players"])!=64: raise RuntimeError("roster shrank")
        time.sleep(1.7)
    delta=[confirmations(p)-n for p,n in zip(paths,before)]
    if min(delta)<2: raise RuntimeError("replication stalled")
    record(dict(passed=True,minUpdates=min(delta),maxUpdates=max(delta),revision=st["revision"]))
except Exception as e:
    record(str(e))
    raise
finally:
    for p in reversed(owned):
        if p.is_running(): p.terminate()
    psutil.wait_procs(owned,timeout=30)

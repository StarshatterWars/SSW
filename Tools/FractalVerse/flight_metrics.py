"""Analyze a completed offline pilot_runs/load_pilots capture. No game or network access."""
from datetime import datetime, timezone
import json
from pathlib import Path
import re
from statistics import quantiles, median
import sys


def stamp(line):
    return datetime.strptime(line[1:24],"%Y.%m.%d-%H.%M.%S:%f").replace(tzinfo=timezone.utc).timestamp()


def summarize(root):
    run=json.loads((root/"run1.json").read_text())
    flights=run["pilots"]
    samples=json.loads((root/"run1.samples.json").read_text())
    windows=run["windows"]
    traffic=[json.loads(line) for line in (root/"run1.traffic.jsonl").read_text().splitlines()]
    frames=[(stamp(line),int(line[26:29])) for line in (root/"run1.log").read_text(errors="replace").splitlines()
            if "[PlayerFlight]" in line]
    assert len(flights)==64 and len(windows)==3
    assert all(p["visible"]==32 for p in flights)
    assert all(sum(p["region"]==region for p in flights)==32 for region in ("Janek","Trellis"))
    # Discovery publishes every two seconds. Discard the first publication
    # interval in both clean windows to exclude stale seat counts.
    windows["clean"][0]+=2.
    population={k:[] for k in windows}
    measured={k:[] for k in windows}
    timings={k:[] for k in windows}
    cockpit=set()
    for log in (root/"run1").glob("*/client.log"):
        sent={}
        previous=0
        last_change=None
        for line in log.read_text(errors="replace").splitlines():
            if "[PairFlight]" not in line and "[LoadFlight]" not in line: continue
            t=stamp(line)
            response=None
            if "[PairFlight]" in line:
                sequence,ack=map(int,re.search(r" sent=(\d+) ack=(\d+)",line).groups())
                sent[sequence]=t
                if ack>previous:
                    if ack in sent and last_change is not None:
                        response=((t-sent[ack])*1000,(t-last_change)*1000)
                    previous=ack
                    last_change=t
            for phase,(a,b) in windows.items():
                if not a+.5<t<b-.25: continue
                if response is not None: timings[phase].append(response)
                if " offset=" in line:
                    population[phase].append((float(line.split(" offset=")[1].split()[0]),
                                               " predicted=1 " in line,log.parent.name))
                elif " dt=" in line:
                    measured[phase].append(1000*float(line.split(" dt=")[1]))
                    if " systems=" in line:
                        assert int(re.search(r"systems=(\d+)",line)[1])>0,line
                        cockpit.add(log.parent.name)
    attempted,dropped=map(sum,zip(*run["packets"].values()))
    assert len(cockpit) in (0,64)
    summary=dict(cockpits=len(cockpit),dropFraction=dropped/attempted)
    for row in traffic:
        phase=row["phase"]
        a,b=windows[phase]
        series=[r for r in samples if a<=r[0]<=b]
        assert min(r[1] for r in series)==64
        events=[r for r in frames if a<=r[0]<=b]
        # UE's printed frame counter wraps every thousand frames.
        assert all(0<=v[0]-u[0]<20 for u,v in zip(events,events[1:]))
        ticks=sum((v[1]-u[1])%1000 for u,v in zip(events,events[1:]))
        duration=events[-1][0]-events[0][0]
        offsets=population[phase]
        peak,_,pilot=max(offsets)
        ack_age,gaps=zip(*timings[phase])
        summary[phase]=dict(
            newestAckMedianMs=median(ack_age),
            newestAckP95Ms=quantiles(ack_age,n=100,method="inclusive")[94],
            ackGapP95Ms=quantiles(gaps,n=100,method="inclusive")[94],longestGapMs=max(gaps),
            serverHz=ticks/duration,
            cpuCores=(series[-1][4]-series[0][4])/(series[-1][0]-series[0][0]),
            rssMiB=max(r[3] for r in series)/1024,
            pending=median(p[phase]["medianPending"] for p in flights),
            p95=quantiles([r[0] for r in offsets],n=100,method="inclusive")[94],
            maximum=peak,peakPilot=pilot,
            activeP95=quantiles([r[0] for r in offsets if r[1]],n=100,method="inclusive")[94],
            clientP95Ms=quantiles(measured[phase],n=100,method="inclusive")[94],
            missingPrediction=sum(not r[1] for r in offsets),samples=len(offsets),
            downMbps=8*row["down"]/(b-a+(2. if phase=="clean" else 0.))/1e6)
    return summary


if __name__=="__main__":
    if not __debug__: raise RuntimeError("Assertions required")
    for arg in sys.argv[1:]:
        print(json.dumps(summarize(Path(arg)),indent=2))

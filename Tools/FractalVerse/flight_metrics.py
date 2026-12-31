"""Analyze a completed offline pilot_runs/load_pilots capture. No game or network access."""
from datetime import datetime, timezone
from bisect import bisect_left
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
    lines=(root/"run1.log").read_text(errors="replace").splitlines()
    # The batch timestamp marks the final tick. Reconstruct the preceding
    # monotonic intervals in wall-clock order for selection by test window.
    scheduler=root/"run1.sched.json"
    trace=json.loads(scheduler.read_bytes()) if scheduler.exists() else []
    ticks_us=[]
    for line in lines:
        if "[FlightTicksUs]" not in line: continue
        end=stamp(line)
        intervals=[int(v) for v in line.split("[FlightTicksUs]")[1].split()]
        assert len(intervals)==30
        for us in reversed(intervals):
            ticks_us.append((end,us))
            end-=us/1e6
    frames=[(stamp(line),int(line[26:29])) for line in lines
            if "[PlayerFlight]" in line]
    duel=(root/"run1.pvp").exists()
    count=4 if duel else 64
    assert len(flights)==count and len(windows)==(1 if duel else 3)
    combat=(root/"run1.combat").exists()
    areas={"Janek"} if (root/"run1.single").exists() else {"Janek","Trellis"}
    size=count//len(areas)
    fleet=(root/"run1.fleet").exists()
    defenders=5 if fleet else int(combat)
    # A destroyed guard can leave the final snapshot during recovery.
    assert all(size<=p["visible"]<=size+defenders for p in flights)
    assert all(sum(p["region"]==region for p in flights)==size for region in areas)
    # Discovery publishes every two seconds. Discard the first publication
    # interval in both clean windows to exclude stale seat counts.
    windows["clean"][0]+=2.
    population={k:[] for k in windows}
    measured={k:[] for k in windows}
    timings={k:[] for k in windows}
    # Attribute residuals only on new acknowledgements. Counting subsequent
    # decay frames would turn one large correction into several incidents.
    corrections={k:[] for k in windows}
    cockpit=set()
    saw_guard=set()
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
                if response is not None:
                    timings[phase].append(response)
                    if " predicted=1 " in line and " offset=" in line:
                        corrections[phase].append((response[1],float(line.split(" offset=")[1].split()[0])))
                if " offset=" in line:
                    population[phase].append((float(line.split(" offset=")[1].split()[0]),
                                               " predicted=1 " in line,log.parent.name))
                elif " dt=" in line:
                    measured[phase].append(1000*float(line.split(" dt=")[1]))
                    if " systems=" in line:
                        assert int(re.search(r"systems=(\d+)",line)[1])>0,line
                        cockpit.add(log.parent.name)
                        if combat and f" visible={size+defenders} " in line:
                            saw_guard.add(log.parent.name)
    attempted,dropped=(0,0) if duel else map(sum,zip(*run["packets"].values()))
    assert len(cockpit) in (0,count)
    summary=dict(cockpits=len(cockpit),dropFraction=None if duel else dropped/attempted)
    profile=root/"run1.profile.json"
    if profile.exists(): summary["profile"]=json.loads(profile.read_bytes())
    if duel:
        assert not combat and areas=={"Janek"} and len(cockpit)==4
        assert all(p["combat"]["volleys"] and p["combat"]["guided"] for p in flights)
        summary["duel"]=dict(bolts=sum("[DuelShot]" in l and "kind=bolt" in l for l in lines),
                             missiles=sum("[DuelShot]" in l and "kind=missile" in l for l in lines),
                             damageEvents=sum("[DuelDamage]" in l for l in lines))
        assert all(summary["duel"].values())
    if combat:
        guards={}
        for line in lines:
            if "[Range] region=" not in line: continue
            area=line.split("region=")[1].split()[0]
            record=guards.setdefault(area,{})
            for key,value in re.findall(r"(\w+)=([0-9.]+)",line):
                record[key]=max(record.get(key,0),float(value))
        summary["combat"]=dict(guards=guards,clientsWithGuard=len(saw_guard),clientsWithShots=sum(p["combat"]["peak"]>0 for p in flights),
            clientsWithMissiles=sum(p["combat"]["guided"] for p in flights),
            pilotsRequestingMissiles=sum(p["combat"]["volleys"]>0 for p in flights))
        from collections import Counter
        summary["combat"]["impactReasons"]=dict(Counter(
            line.split("[ScreenImpact] ")[1].split(" victim=")[0] for line in lines if "[ScreenImpact] " in line))
        summary["combat"]["killsByWeapon"]=dict(Counter(
            line.split("[ScreenKill] ")[1].split(" target=")[0] for line in lines if "[ScreenKill] " in line))
        if fleet:
            escorts={m[1]:int(m[2]) for line in lines if (m:=re.search(
                r"\[RangeEscort\] name=(\S+).* mounts=(\d+)",line))}
            assert set(escorts)=={"Courageous","Asher","Shaw","Wardstone"} and min(escorts.values())>0,escorts
            oob=Path(__file__).resolve().parents[2]/"Content/GameData/Campaigns/OOB/Alliance.json"
            group=next(g for g in json.loads(oob.read_text(encoding="utf-8-sig")) if g["Row"]=="4th CVBG [Orion]")
            expected={(u["UnitName"],str(u["UnitRegnum"]),u["UnitDesign"]) for u in group["Unit"]}
            actual={m.groups() for line in lines if (m:=re.search(
                r"\[RangeEscort\] name=(\S+) registry=(\S+) design=(\S+)",line))}
            assert actual|{("Orion","6","Orion")}==expected,(actual,expected)
            destroyed=[line for line in lines if "[ScreenKill]" in line]
            assert len({line.split(" target=")[1].split()[0] for line in destroyed})==len(destroyed)
            kills=Counter(line.split(" source=")[1].strip() for line in destroyed)
            summary["combat"]["carrierSpawns"]=sum("[RangeStart]" in line for line in lines)
            summary["combat"]["escortLastHull"]={m[1]:float(m[2]) for line in lines if (m:=re.search(
                r"\[RangeCredits\] ship=(\S+) hits=\d+ hull=([0-9.]+)",line))}
            summary["combat"]["escortMounts"]=escorts
            summary["combat"]["firesByHull"]=dict(Counter(line.split(" from=")[1].split()[0]
                for line in lines if "[ScreenFire] " in line))
            summary["combat"]["impactsByHull"]=dict(Counter(line.split(" victim=")[1].strip()
                for line in lines if "[ScreenImpact] " in line and " victim=" in line))
            summary["combat"]["killsByHull"]=dict(kills)
            summary["combat"]["carrierCredits"]=guards["Janek"]["intercepts"]
            summary["combat"]["fleetKills"]=sum(kills.values())
            motion={}
            for line in lines:
                sample=re.search(r"\[ScreenMotion\] ship=(\S+) x=([-0-9.]+) z=([-0-9.]+) error=([0-9.]+)",line)
                if sample:
                    motion.setdefault(sample[1],[]).append(tuple(map(float,sample.groups()[1:])))
            if motion:
                assert set(motion)==set(escorts)|{"Orion"},motion.keys()
                travel={}
                for ship,positions in motion.items():
                    x0,z0,_=positions[0]
                    travel[ship]=dict(samples=len(positions),
                        excursion=max(((x-x0)**2+(z-z0)**2)**.5 for x,z,_ in positions),
                        maxStationError=max(e for x,z,e in positions))
                    assert len(positions)>=3 and travel[ship]["excursion"]>25 and travel[ship]["maxStationError"]<250,(ship,travel[ship])
                summary["combat"]["movement"]=travel
        summary["combat"]["verified"]=(
            set(guards)==areas and len(saw_guard)==64 and
            all(g.get("gunners")==size and g.get("launchers")==size and
                all(g.get(key,0)>0 for key in ("bolts","missiles","defense","damage"))
                for g in guards.values()) and
            (any(kills[name]>0 for name in escorts) if fleet else
             all(g.get("intercepts",0)>0 for g in guards.values())) and
            summary["combat"]["pilotsRequestingMissiles"]==64 and
            summary["combat"]["clientsWithShots"]==64 and
            summary["combat"]["clientsWithMissiles"]==64)
    for row in traffic:
        phase=row["phase"]
        a,b=windows[phase]
        series=[r for r in samples if a<=r[0]<=b]
        assert min(r[1] for r in series)==count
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
            newestAckP99Ms=quantiles(ack_age,n=100,method="inclusive")[98],
            ackGapP99Ms=quantiles(gaps,n=100,method="inclusive")[98],
            ackGapP95Ms=quantiles(gaps,n=100,method="inclusive")[94],longestGapMs=max(gaps),
            serverHz=ticks/duration,
            cpuCores=(series[-1][4]-series[0][4])/(series[-1][0]-series[0][0]),
            rssMiB=max(r[3] for r in series)/1024,
            pending=median(p[phase]["medianPending"] for p in flights),
            p95=quantiles([r[0] for r in offsets],n=100,method="inclusive")[94],
            maximum=peak,peakPilot=pilot,
            activeP99=quantiles([r[0] for r in offsets if r[1]],n=100,method="inclusive")[98],
            activeP95=quantiles([r[0] for r in offsets if r[1]],n=100,method="inclusive")[94],
            clientP95Ms=quantiles(measured[phase],n=100,method="inclusive")[94],
            missingPrediction=sum(not r[1] for r in offsets),samples=len(offsets),
            downMbps=8*row["down"]/(b-a+(2. if phase=="clean" else 0.))/1e6)
        for label,late in (("upTo250ms",False),("over250ms",True)):
            values=[offset for gap,offset in corrections[phase] if (gap>250)==late]
            if values:
                summary[phase][label]=dict(count=len(values),over1m=sum(v>1 for v in values),
                    p95=quantiles(values,n=100,method="inclusive")[94] if len(values)>1 else values[0],
                    peak=max(values))
        if ticks_us:
            values=[us*.001 for t,us in ticks_us if a<=t<b]
            assert len(values)>20*(b-a)
            summary[phase]["pace"]=dict(ticks=len(values),hz=1000*len(values)/sum(values),
                p50Ms=median(values),p95Ms=quantiles(values,n=100,method="inclusive")[94],
                p99Ms=quantiles(values,n=100,method="inclusive")[98],maxMs=max(values),
                within1ms=sum(abs(ms-1000/30)<=1 for ms in values)/len(values),
                over40ms=sum(ms>40 for ms in values))
            if trace:
                # Approximate attribution only. Scheduler counters are sampled
                # at 5 ms and the log timestamp has millisecond precision.
                costs=[]
                for end,us in ticks_us:
                    if not a<=end<b: continue
                    i=bisect_left(trace,[end-us/1e6])
                    j=bisect_left(trace,[end])
                    if j>=len(trace) or j<=i: continue
                    costs.append((us*.001,(trace[j][1]-trace[i][1])/1e6,(trace[j][2]-trace[i][2])/1e6))
                if costs:
                    summary[phase]["mainThread"]=dict(
                        medianCpuMs=median(item[1] for item in costs),
                        p95CpuMs=quantiles([item[1] for item in costs],n=100,method="inclusive")[94],
                        maxRunnableWaitMs=max(item[2] for item in costs),
                        slowestTickCpuWaitMs=sorted(costs,reverse=True)[:3])
    return summary


if __name__=="__main__":
    if not __debug__: raise RuntimeError("Assertions required")
    for arg in sys.argv[1:]:
        summary=summarize(Path(arg))
        print(json.dumps(summary,indent=2))
        if "combat" in summary and not summary["combat"]["verified"]:
            raise SystemExit("Combat evidence incomplete")

"""Offline Linux integration. Independent processes and disposable loopback worlds."""
import json, math, multiprocessing, os, sys, tempfile, time
from pathlib import Path
from timeline_audit import running

def run(exe,data,fixture,state):
    ctx=multiprocessing.get_context("fork")
    with running(exe,data,state) as call:
        call("/v1/commands",dict(action="bootstrap_npc",format="SSW-UE-NPC-1",
             sourceId="audit",handoffId="offline",snapshot=json.loads(fixture.read_bytes())))
        world=call("/v1/universe")["worldId"]
        def send(action,status=200,**kw):
            return call("/v1/commands",dict(action=action,worldId=world,**kw),status,regional=True)
        def group():
            frame=send("fleet_view",region="Jarnell")
            only,=[r for r in frame["near"] if r["name"]=="Orison"]
            return frame["at"],only
        start=group()[1]
        goal=start["positionM"].copy()
        goal[0]+=200
        route=send("fleet_order",formationId=start["id"],version=start["version"],
            id="move",order="transit",endM=goal,maxSpeedMps=100)["formation"]
        def client(pipe,system):
            samples=[]
            for _ in range(5):
                before=time.monotonic()
                status=call("/status")
                after=time.monotonic()
                assert int(status["serverUtcPrecise"])==status["serverUtc"]
                samples.append((after-before,status["serverUtcPrecise"]-(after+before)/2))
            snap=call("/v1/universe/systems/"+system)
            assert snap["worldId"]==world and snap["catalogVersion"]==status["universe"]["catalogVersion"]
            _,row=group()
            pipe.send((os.getpid(),min(samples)[1],row["hulls"]))
            at=pipe.recv()
            u=(at-row["depart"])/(row["arrive"]-row["depart"])
            assert 0<u<1
            s=u**3*(10-15*u+6*u*u)
            pipe.send([a+(b-a)*s for a,b in zip(row["startM"],row["endM"])])
        clients=[]
        for system in ("Jarnell","Janus"):
            parent,child=ctx.Pipe()
            proc=ctx.Process(target=client,args=(child,system))
            proc.start()
            assert parent.poll(15)
            clients.append((parent,proc,parent.recv()))
            time.sleep(.25)
        a,b=[c[2] for c in clients]
        assert a[0]!=b[0] and a[2]==b[2]==start["hulls"]
        skew=abs(a[1]-b[1])
        assert skew<.025,skew
        at,observed=group()
        for pipe,proc,_ in clients:
            pipe.send(at)
            assert pipe.poll(10)
            assert math.dist(pipe.recv(),observed["positionM"])<.001
            proc.join(10)
            assert proc.exitcode==0
        print(f"Independent clients: clock skew {skew*1000:.3f} ms and identical timestamped fleet predictions")
        time.sleep(max(0,route["arrive"]-time.time()+.05))

        def lease(op,worker,row,status=200,**kw):
            return send(op,status,formationId=row["id"],version=row["version"],
                        worker=worker,region="Jarnell",id=op+"-"+worker+"-"+str(row["version"]),**kw)
        def crash():
            row=lease("handoff","primary",group()[1])["formation"]
            row=lease("accept_handoff","primary",row)["formation"]
            first=next(iter(row["hulls"].values()))
            first.update(fuel=.41,damage=.18,ammo={"Mk7":9})
            lease("combat_checkpoint","primary",row,hulls=row["hulls"],positionM=goal)
            os._exit(17)  # no return_fleet and no shutdown callbacks in this child
        worker=ctx.Process(target=crash)
        worker.start()
        worker.join(30)
        assert worker.exitcode==17,worker.exitcode
        now,orphan=group()
        assert orphan["owner"]=="regional" and orphan["worker"]=="primary"
        lease("handoff","standby",orphan,400,recover=True)
        print("Worker exited mid-combat, early takeover rejected. Waiting for actual lease expiry.")
        time.sleep(max(0,orphan["expires"]-now+.1))
        def standby():
            row=lease("handoff","standby",orphan,recover=True)["formation"]
            lease("handoff","other",orphan,400,recover=True)
            row=lease("accept_handoff","standby",row)["formation"]
            lease("return_fleet","primary",row,400,hulls=row["hulls"],positionM=goal)
            assert row["hulls"]==orphan["hulls"] and row["positionM"]==goal
            assert next(iter(row["hulls"].values()))["ammo"]=={"Mk7":9}
            lease("return_fleet","standby",row,hulls=row["hulls"],positionM=goal)
        replacement=ctx.Process(target=standby)
        replacement.start()
        replacement.join(30)
        assert replacement.exitcode==0
        recovered=group()[1]
        assert recovered["owner"]=="universe" and recovered["hulls"]==orphan["hulls"]
        print("Replacement restored checkpoint and returned ownership after 120 s, stale writes rejected")

if __name__=="__main__":
    with tempfile.TemporaryDirectory() as directory:
        run(*(Path(arg).resolve() for arg in sys.argv[1:4]),Path(directory))

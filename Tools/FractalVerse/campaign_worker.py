"""Private regional adapter. Own one session and one tactical battle per campaign run."""
import json
import time
import urllib.request
from matchmaker import Battle
from region_pool import Universe, publish

class CampaignLink:
    def __init__(self,adapter,world,session):
        self.service=Universe(adapter)
        self.world=world
        self.session=session

    def request(self,operation,**fields):
        req=urllib.request.Request(self.service.url+"/v2/campaigns/"+operation,
            json.dumps(dict(fields,worldId=self.world)).encode(),
            dict(self.service.headers,**{"X-SSW-Session":self.session}))
        with self.service.http.open(req,timeout=15) as response:
            result=json.load(response)
        if result.get("worldId",self.world)!=self.world:
            raise ValueError("wrong campaign")
        return result

    def read(self,path,body):
        if path!="/v1/commands" or body.get("worldId")!=self.world:
            raise ValueError("unscoped campaign checkpoint")
        return self.request("regional",**body)

    def battle(self,worker,policy):
        if not policy:raise ValueError("explicit campaign formations required")
        return Battle(worker,self,set(policy))

    def debrief(self,attempt,events):
        """Reduce a trusted simulation event stream. Never accept a client outcome."""
        meta=self.request("state")["campaign"]
        if any(m["attemptId"]==attempt for m in meta["missions"]):
            return next(m for m in meta["missions"] if m["attemptId"]==attempt)
        flight=meta["sortie"]
        if flight["attemptId"]!=attempt:raise ValueError("stale debrief")
        mission=flight["missionId"]
        payload=dict(missionId=mission,attemptId=attempt,expectedStep=len(meta["missions"]))
        goals={}
        fields=set()
        group=None
        for e in events:
            if e["type"]=="primary":goals[e["id"]]=e["status"]
            elif e["type"]=="minefield" and e["region"]=="Trellis" and e["remaining"]==0:
                if e["name"] in {"Minefield "+c for c in "ABCDE"}:fields.add(e["name"])
            elif e["type"]=="formation":
                if group is not None:raise ValueError("ambiguous target")
                group={k:e[k] for k in ("faction","groupType","groupId","remaining")}
            elif e["type"]=="loss" and e["id"]=="Dantari/805":
                fields.add("Udel 805")
        if fields:payload["trellisResults"]=sorted(fields)
        if group:payload["operationResult"]=group
        if mission.endswith(".json") and mission.startswith(("IS_Defend_Titan","FS_Defend_Titan","IS_Patrol_Iron","FS_Patrol_Iron","Zolon_")):
            if not goals:raise ValueError("no primary objectives")
            report=dict(success=all(v=="complete" for v in goals.values()))
            if "Defend_Titan" in mission:
                rows=self.request("regional",action="fleet_view",region="Borova")["near"]
                report["titanAlive"]=any("Alliance/3" in row["hulls"] and
                    row["hulls"]["Alliance/3"]["name"]=="Titan" for row in rows)
            payload["operationResult"]=report
        return self.request("complete",**payload)["campaign"]["missions"][-1]

    def run(self,worker,policy,attempt,timeout=1800):
        """Consume only the local dedicated worker's sealed sortie report after returning ships."""
        meta=self.request("state")["campaign"]
        flight=meta["sortie"]
        if flight["attemptId"]!=attempt:raise ValueError("stale sortie")
        publish(worker.world/"sortie-order.json",dict(instance=worker.instance,worldId=self.world,
                campaign=int(meta["campaignId"]),missionId=flight["missionId"],attemptId=attempt))
        battle=self.battle(worker,policy)
        deadline=time.monotonic()+timeout
        path=worker.world/"sortie-result.json"
        events=None
        renew=time.monotonic()+30
        while time.monotonic()<deadline and worker.proc.poll() is None:
            if time.monotonic()>=renew:
                current=self.request("state")["campaign"].get("sortie",{})
                if current.get("attemptId")!=attempt:raise ValueError("sortie no longer live")
                renew=time.monotonic()+30
            if path.exists() and events is None:
                doc=json.loads(path.read_bytes())
                if (doc["instance"],doc["attemptId"],doc["worldId"],doc["missionId"])==(worker.instance,attempt,self.world,flight["missionId"]):
                    events=doc["events"]
            battle.step(events is None,0)
            if battle.done and events is not None:return self.debrief(attempt,events)
            time.sleep(.2)
        raise RuntimeError("Campaign worker interrupted before debrief")


def supervise(binary, adapter, folder, port, ticket):
    # The supervisor creates a private ticket. No credentials go on the UE command line.
    from region_pool import Worker
    link=CampaignLink(adapter,ticket["worldId"],ticket["session"])
    flight=link.request("state")["campaign"]["sortie"]
    if flight["attemptId"]!=ticket["attemptId"]:raise ValueError("wrong attempt")
    worker=Worker(binary,adapter,folder,ticket["region"],port,("-SSWManagedFleet",))
    try:
        deadline=time.monotonic()+90
        while not worker.heartbeat():
            if worker.proc.poll() is not None or time.monotonic()>deadline:
                raise RuntimeError("campaign worker failed to start")
            time.sleep(.25)
        return link.run(worker,ticket["formations"],ticket["attemptId"])
    finally:
        worker.stop()


if __name__=="__main__":
    import argparse,sys
    from pathlib import Path
    cli=argparse.ArgumentParser(description="Run one regional sortie with a private broker ticket on stdin")
    for arg in ("binary","adapter","folder"):cli.add_argument(arg,type=Path)
    cli.add_argument("port",type=int)
    args=cli.parse_args()
    supervise(args.binary.resolve(),args.adapter.resolve(),args.folder.resolve(),args.port,json.load(sys.stdin))

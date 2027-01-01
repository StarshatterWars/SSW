"""Regional result and launcher schedule regression using isolated campaign clocks."""
import json
from pathlib import Path
import shutil
import sys
import tempfile
import time
from timeline_audit import running

exe,source,fixture=map(lambda p:Path(p).resolve(),sys.argv[1:4])
with tempfile.TemporaryDirectory() as tmp:
    root=Path(tmp)
    data=root/"data"
    for line in (Path(__file__).resolve().parents[1]/"universe-catalog.txt").read_text().splitlines():
        if not line or line.startswith("#"):continue
        (data/line).parent.mkdir(parents=True,exist_ok=True)
        shutil.copyfile(source/line,data/line)
    shutil.copytree(source/"Campaigns/OOB",data/"Campaigns/OOB",dirs_exist_ok=True)
    file=data/"Agents/mission_titles.json"
    titles=json.loads(file.read_bytes())
    for c in "345":
        for key in titles["missionStartSeconds"][c]:titles["missionStartSeconds"][c][key]=0
    file.write_text(json.dumps(titles))
    base="/v2/campaigns/"
    state=root/"state"
    def request(op="state",status=200,regional=False,**body):
        return call(base+op,dict(worldId=world,**body),status,session=session,regional=regional)
    def start(c):
        global world,session
        world=call(base+"create",dict(pilotId="host",campaignId=c,mode="solo"),graduate="host")["worldId"]
        session=call(base+"join",dict(worldId=world,pilotId="host"),graduate="host")["session"]
    def fly(key,result=None):
        step=len(request()["campaign"]["missions"])
        args=dict(missionId=key,attemptId="flight"+str(step),expectedStep=step)
        request("sortie",aircraft=["Falcon"],**args)
        if result is not None:
            args["operationResult"]=result
            request("complete",403,**args)
        request("complete",regional=True,**args)
        request("complete",regional=True,**args)
        assert len(request()["campaign"]["missions"])==step+1
    def blocked(key):
        assert request()["nextStory"]["blocked"]
        request("sortie",409,missionId=key,attemptId="early",aircraft=["Falcon"],expectedStep=len(request()["campaign"]["missions"]))
    def battle(t,g,v):
        fly("strike",dict(faction="Marakan Hegemony",groupType=t,groupId=g,remaining=v))
    with running(exe,data,state) as call:
        call("/v1/commands",dict(action="bootstrap_npc",format="SSW-UE-NPC-1",sourceId="audit",handoffId="fixture",snapshot=json.loads(fixture.read_bytes())))
        future=int(time.time())+900
        for c in ("3","4","5","03","Operation Firestorm","Operation Nightfall"):
            call(base+"create",dict(pilotId="outsider",campaignId=c,mode="coop",public=True),403,graduate="outsider")
        for c in "23":
            call(base+"create",dict(pilotId="public"+c,campaignId=c,mode="coop",public=c!="3",startsAtUtc=future+int(c)),graduate="public"+c)
        assert not call(base+"news",dict(pilotId="cadet"))["bulletins"]
        for alive in [False,True]:
            start("3")
            fly("3001");fly("3002");blocked("3003")
            call(base+"join",dict(worldId=world,pilotId="outsider"),403,graduate="outsider")
            def fleet():
                return request("regional",regional=True,action="fleet_view",region="Borova")["near"]
            titan=next(r for r in fleet() if "Alliance/3" in r["hulls"])
            if not alive:
                for action in ("handoff","accept_handoff","return_fleet"):
                    extra={}
                    if action=="return_fleet":
                        titan["hulls"]["Alliance/3"].update(damage=1,status="destroyed",positionM=titan["positionM"])
                        extra=dict(hulls=titan["hulls"],positionM=titan["positionM"])
                    titan=request("regional",regional=True,action=action,id="test-"+action,
                        formationId=titan["id"],version=titan["version"],region="Borova",worker="test-worker",**extra)["formation"]
            fly("FS_Defend_Titan.json",dict(success=True,titanAlive=alive))
            assert request()["campaign"]["operations"]["titan"]==("saved" if alive else "destroyed")
            fly("3003")
            request("leave")
        saved=world
        start("4")
        fly("4001");fly("4004")
        fly("Zolon_IS_Patrol.json",dict(success=False));blocked("4005")
        fly("Zolon_BG_Patrol.json",dict(success=True));fly("4005");fly("4007")
        battle(7,3,10000);blocked("4009");battle(7,3,9999);fly("4009")
        request("leave")
        start("5")
        fly("5001");fly("5003");fly("5008");blocked("5009")
        battle(11,4,1999);fly("5009")
        battle(7,9,3999);blocked("5012")
        battle(11,12,1999);fly("5012")
        battle(7,9,2999)
        assert request()["campaign"]["operations"]["victoryMarker"]==2999
        request("leave")
    with running(exe,data,state) as call:
        world=saved
        session=call(base+"join",dict(worldId=world,pilotId="host"),graduate="host")["session"]
        assert request()["campaign"]["operations"]["titan"]=="saved"
        assert any(f["hulls"].get("Alliance/3",{}).get("name")=="Titan" for f in fleet())
        assert call("/campaign-starts",authority=False)["starts"]==[dict(campaignId=c,startsAtUtc=future+int(c)) for c in "2"]
        print("Passed campaign sets 3-5, regional authority, duplicate debriefs, restart, public launcher schedule and private filtering.")

"""Disposable loopback test. Compress each distinct mission gap to two seconds."""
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
    starts=titles["missionStartSeconds"]["2"]
    legs=titles["missionOrder"]["2"]
    assert len(legs)==11 and "2291" not in legs
    assert [starts[i] for i in legs]==sorted(starts[i] for i in legs)
    print("Highland",[(i,starts[i]) for i in legs])
    unique=sorted(set(starts.values()))
    for key in starts:starts[key]=2*unique.index(starts[key])
    file.write_text(json.dumps(titles))
    base="/v2/campaigns/"
    state=root/"state"
    def login():
        return call(base+"join",dict(worldId=world,pilotId="host"),graduate="host")["session"]
    def request(op="state",status=200,**body):
        return call(base+op,dict(worldId=world,**body),status,session=session)
    with running(exe,data,state) as call:
        call("/v1/commands",dict(action="bootstrap_npc",format="SSW-UE-NPC-1",sourceId="audit",handoffId="fixture",snapshot=json.loads(fixture.read_bytes())))
        world=call(base+"create",dict(campaignId="2",pilotId="host",mode="coop",public=True),graduate="host")["worldId"]
        session=login()
        assert request()["campaignPaused"]
        for op,fetch in [("news",lambda:call(base+"news",dict(pilotId="cadet"))),("state",request)]:
            samples=[]
            for _ in range(32):
                start=time.perf_counter()
                result=fetch()
                samples.append((time.perf_counter()-start)*1000)
            print(op,"first/median/p95 ms",*[round(v,2) for v in (samples[0],sorted(samples)[15],sorted(samples)[30])],
                  "JSON bytes",len(json.dumps(result,separators=(",",":")).encode()))
            if op=="news":assert len(result["bulletins"])==1
        request("sortie",409,missionId="2206",attemptId="skip",expectedStep=0,aircraft=["Falcon"])
        for n,mission in enumerate(legs):
            expected=starts[mission]
            if n and expected>starts[legs[n-1]]:
                request("sortie",409,missionId=mission,attemptId="early",expectedStep=n,aircraft=["Falcon"])
                if n==1:
                    request("leave")
                    time.sleep(3.1)
                    session=login()
                else:time.sleep(2.1)
            reply=request()
            assert reply["campaignSeconds"]==expected and reply["campaignPaused"],(mission,reply["campaignSeconds"])
            assert reply["nextStory"]["missionId"]==mission and reply["nextStory"]["timeReached"]
            if n==1:
                late=call(base+"join",dict(worldId=world,pilotId="late"),graduate="late")["session"]
                briefing=call(base+"state",dict(worldId=world),session=late)
                assert briefing["nextStory"]==reply["nextStory"] and briefing["flown"]==[]
                assert briefing["catchUp"]==[titles["missions"]["2"][legs[0]]]
            args=dict(missionId=mission,attemptId="flight"+mission,expectedStep=n)
            request("sortie",aircraft=["Falcon","Falcon2","Falcon3"],**args)
            if n==0:call(base+"join",dict(worldId=world,pilotId="late"),409,graduate="late")
            if n==1:
                # Simulate the worker reporting six confirmed world-state changes.
                call(base+"complete",dict(worldId=world,**args,trellisResults=["Udel 805"]+["Minefield "+c for c in "ACEDB"]),session=session,regional=True)
            else:request("complete",**args)
            request("complete",**args)
        assert len(request()["campaign"]["missions"])==len(legs)
        assert request()["flown"]==legs
        assert call(base+"state",dict(worldId=world),session=late)["flown"]==legs[1:]
        print("Passed every Highland leg, offline hold, early and skipped starts, duplicate debrief.")


    # A routine dynamic job is logged but cannot consume a narrative milestone.
    with running(exe,data,state) as call:
        world=call(base+"create",dict(campaignId="2",pilotId="host",mode="coop"),graduate="host")["worldId"]
        session=login()
        before=request()
        args=dict(missionId="patrol-test",attemptId="dynamic-test",expectedStep=0)
        request("sortie",aircraft=["Falcon"],**args)
        request("complete",**args)
        after=request()
        assert after["nextStory"]==before["nextStory"] and after["campaignPaused"]
        assert after["campaignSeconds"]==0 and after["flown"]==["patrol-test"]
        print("Dynamic patrol recorded without consuming or advancing the story.")

    # Synthetic forward branch in the test catalog only. Skip the second gate.
    titles["missionBranches"]={"2":{"2203":{"rescued":"2252","lost":"2204"}}}
    file.write_text(json.dumps(titles))
    with running(exe,data,state) as call:
        world=call(base+"create",dict(campaignId="2",pilotId="host",mode="coop",public=True),graduate="host")["worldId"]
        session=login()
        args=dict(missionId="2203",attemptId="branch",expectedStep=0)
        request("sortie",aircraft=["Falcon"],**args)
        request("complete",403,outcome="lost",**args)
        def result(outcome,status=200):
            return call(base+"complete",dict(worldId=world,outcome=outcome,**args),status,session=session,regional=True)
        result("unknown",400)
        result("lost")
        result("lost")
        result("rescued",409)
        assert request()["nextStory"]["missionId"]=="2204"
        def combat(step,facts):
            flight=dict(missionId="dynamic"+str(step),attemptId="combat"+str(step),expectedStep=step)
            request("sortie",aircraft=["Falcon"],**flight)
            request("complete",403,trellisResults=facts,**flight)
            call(base+"complete",dict(worldId=world,**flight,trellisResults=["wrong ship"]),400,session=session,regional=True)
            payload=dict(worldId=world,**flight,trellisResults=facts)
            for _ in range(2):call(base+"complete",payload,session=session,regional=True)
        combat(1,["Udel 805"])
        combat(2,["Minefield D","Minefield A","Minefield E","Minefield B","Minefield A"])
        request("leave")
    with running(exe,data,state) as call:
        time.sleep(4.1)
        session=login()
        reply=request()
        assert reply["campaignSeconds"]==4 and reply["campaignPaused"]
        assert reply["nextStory"]["missionId"]=="2204" and reply["flown"]==["2203","dynamic1","dynamic2"]
        late=call(base+"join",dict(worldId=world,pilotId="late"),graduate="late")["session"]
        briefing=call(base+"state",dict(worldId=world),session=late)
        assert briefing["catchUp"]==[titles["missions"]["2"]["2203"]]
        assert briefing["nextStory"]==reply["nextStory"]
        request("sortie",409,missionId="2252",attemptId="excluded",expectedStep=3,aircraft=["Falcon"])
        assert reply["nextStory"]["blocked"] and len(reply["nextStory"]["completedObjectives"])==5
        request("sortie",409,missionId="2204",attemptId="premature",expectedStep=3,aircraft=["Falcon"])
        combat(3,["Minefield C"])
        assert not request()["nextStory"]["blocked"]
        request("sortie",missionId="2204",attemptId="relief",expectedStep=4,aircraft=["Falcon"])
        print("All five fields plus Udel required. Out-of-order combat, retry and restart passed.")
        print("Shared branch, protected outcome, restart, clock, skipped leg and late arrival passed.")

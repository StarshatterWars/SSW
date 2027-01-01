"""Late crew can fly unrelated templates without touching the campaign ledger."""
from timeline_audit import running
import packaged_fleet as pkg
import tempfile, sys
from pathlib import Path

with tempfile.TemporaryDirectory() as tmp, running(Path(sys.argv[1]),pkg.DATA,Path(tmp)) as call:
    pkg.bootstrap(call,Path(tmp))
    route="/v2/campaigns/"
    world=call(route+"create",dict(campaignId="2",pilotId="host",mode="coop",public=True),graduate="host")["worldId"]
    def op(action,session=None,status=200,**kwargs):
        return call(route+action,dict(worldId=world,**kwargs),status,session=session,regional=action=="complete",graduate=kwargs.get("pilotId"))
    host=op("join",pilotId="host")["session"]
    def start(key,n):
        op("sortie",host,aircraft=["Falcon"],missionId=key,expectedStep=n,attemptId=key)
    def finish(key,n):
        op("complete",host,missionId=key,expectedStep=n,attemptId=key)
    start("2203",0)
    finish("2203",0)
    late=op("join",pilotId="late")["session"]
    before=op("state",late)
    print(before["nextStory"])
    assert before["catchUp"] and before["independentOffers"]
    op("patrol",late,400,templateId="2204")
    job=op("patrol",late,templateId="IS_Patrol_01")["independentSortie"]
    op("patrol",late,409,templateId="IS_Escort_01")
    op("complete",late,409,attemptId=job["attemptId"],missionId="2204",expectedStep=1)
    op("endpatrol",late,409,attemptId="another")
    op("endpatrol",late,attemptId=job["attemptId"])
    after=op("state",late)
    for key in ("missions","waiting","sortieHistory","trellisResults","operations","holdAtSeconds","clockAnchorUtc"):
        assert before["campaign"].get(key)==after["campaign"].get(key),key
    op("patrol",late,templateId="IS_Escort_01")
    op("leave",late)
    late=op("join",pilotId="late")["session"]
    assert "independentSortie" not in op("state",late)
    print("PASS late join, isolated sorties, no story effects, stale result, disconnect")


"""Loopback campaign progression. Synthetic objective events, real regional and registry APIs."""
import json,sys,time,uuid,urllib.error
from pathlib import Path
import packaged_fleet as pkg
sys.path.insert(0,str(pkg.ROOT/"Tools/FractalVerse"))
from region_pool import Universe,Worker
from campaign_worker import CampaignLink
root=Path(sys.argv[1])
adapter=root/"adapter"
server=Universe(adapter)
titles=json.loads((root/"data/Agents/mission_titles.json").read_bytes())
def api(op,who,**body):
    old=server.headers.copy()
    try:
        server.headers["X-SSW-Graduate"]=who
        return server.read("/v2/campaigns/"+op,dict(body,pilotId=who))
    finally:server.headers=old
def join(c,n,count):
    crew=[f"1:Flight{c}{n}-{i}" for i in range(count)]
    w=api("create",crew[0],campaignId=c,mode="coop",public=False)["worldId"]
    links=[]
    for p in crew:
        if links:links[0].request("grant",memberId=p)
        links.append(CampaignLink(adapter,w,api("join",p,worldId=w)["session"]))
    return links
def start(link,mission,planes):
    state=link.request("state")
    while state.get("nextStory",{}).get("missionId")==mission and not state["nextStory"]["timeReached"]:
        time.sleep(.3);state=link.request("state")
    attempt=uuid.uuid4().hex
    link.request("sortie",missionId=mission,attemptId=attempt,expectedStep=len(state["campaign"]["missions"]),aircraft=planes)
    return attempt
primary=[dict(type="primary",id="patrol",status="complete")]
def run(c,count,size):
    groups=[join(c,i,size) for i in range(count)]
    print("joined",c,count*size,flush=True)
    catalog={}
    for path in (pkg.DATA/"Campaigns"/("0"+c)/"Story").glob("*.json"):
        d=json.loads(path.read_bytes())
        catalog[str(d["id"])]=[f"{e['design']}-{i}" for e in d["element"] if e["player"]>0 for i in range(e["count"])]
    def leg(mission,events=None):
        flights=[]
        for team in groups:
            link=team[0]
            flights.append((link,start(link,mission,catalog.get(mission,["Falcon-0","Falcon-1"]))))
        print("in flight",mission,len(flights),flush=True)
        time.sleep(4 if c=="2" else .5)
        for link,a in flights:
            record=link.debrief(a,events or primary)
            assert record["attemptId"]==a
            assert link.debrief(a,events or primary)==record
        for team in groups:
            for member in team[1:]:member.request("state")
    def strike(t,g,value):
        leg("Strike-"+str(t)+"-"+str(g),[dict(type="formation",faction="Marakan Hegemony",groupType=t,groupId=g,remaining=value)])
    for mission in titles["missionOrder"][c]:
        if mission=="2204":
            leg("Trellis sweep",[dict(type="minefield",region="Trellis",name="Minefield "+x,remaining=0) for x in "ABCDE"])
            assert all(t[0].request("state")["nextStory"]["blocked"] for t in groups)
            leg("Kitts interception",[dict(type="loss",id="Dantari/805")])
        if mission=="3003":leg("FS_Defend_Titan.json")
        if mission=="4005":leg("Zolon_IS_Patrol.json")
        if mission=="4009":strike(7,3,9999);strike(7,5,8999)
        if mission=="5009":strike(11,4,1999)
        if mission=="5012":strike(11,12,1999);strike(7,9,3999)
        leg(mission)
    if c=="3":leg("IS_Patrol_Iron.json")
    if c=="5":strike(7,9,2999)
    for team in groups:
        link=team[0]
        frame=link.request("state")
        assert not frame.get("nextStory")
        log=frame["campaign"]["missions"]
        seen={pilot for m in log for pilot in m["crew"]}
        assert len(seen)==size,(seen,size)
        assert [m["missionId"] for m in log if m["missionId"] in catalog]==titles["missionOrder"][c]
        print("PASS",c,link.world[:16],len(log),"sorties",len(seen),"pilots",frame["campaign"].get("operations"))
        for member in team:member.request("leave")
if __name__=="__main__":
    for c in sys.argv[2]:run(c,4 if c=="2" else 1,8 if c=="2" else 2)

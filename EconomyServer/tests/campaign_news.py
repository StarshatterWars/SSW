"""Audit campaign news against individual authored blocks, never a preceding event."""
import json
import re
import sys
from pathlib import Path

ROOT=Path(__file__).resolve().parents[2]
def read(p):
    return json.loads(p.read_bytes())

def blocks(n):
    raw=(ROOT/f"ArtSource/LegacyData/Campaigns/{n:02}/campaign.def").read_text(encoding="latin1")
    clean=re.sub(r'//[^\n]*|/\*.*?\*/','',raw,flags=re.S)
    return re.split(r'(?im)^\s*action\s*:\s*\{',clean)[1:]

def field(b,k,default=""):
    m=re.search(r'(?im)^\s*'+k+r'\s*:\s*(?:"([^"]*)"|([\w.-]+))',b)
    return (m[1] if m[1] is not None else m[2]) if m else default

def req(s):
    r={k.lower():v.strip('"') for k,v in re.findall(r'(\w+)\s*:\s*("[^"]*"|[\w.-]+)',s)}
    assert r.keys() <= set("action status not c1 c2 group_type group_id comp intel score".split()),r
    kinds={"":0,"fleet":7,"destroyer_squadron":8,"battle_group":9,"carrier_group":10,"battalion":11,"minefield":12}
    return dict(action=int(r.get("action",0)),status=r.get("status","UNKNOWN").upper(),
                notAction=r.get("not","").lower()=="true",combatant1=r.get("c1",""),combatant2=r.get("c2",""),
                groupType=kinds[r.get("group_type","").lower()],groupId=int(r.get("group_id",0)),
                comp="LT LE GT GE EQ RLT RLE RGT RGE REQ".split().index(r.get("comp","LT").upper()),
                intel=r.get("intel","UNKNOWN").upper(),score=int(float(r.get("score",0))))

def audit(n,apply):
    d=ROOT/f"Content/GameData/Campaigns/{n:02}"
    f=d/"actions.json"
    data=read(f)
    rows=data["actions"]
    scenes={p.stem.lower():p.stem for p in (d/"Scenes").glob("*.json")}
    counts={}
    for b,a in zip(blocks(n),rows,strict=True):
        assert int(field(b,"id"))==a["id"]
        if a["type"]!="event":
            expected=dict(requirement=[req(s) for s in re.findall(r'(?im)^\s*req\s*:\s*\{([^}]+)',b)],
                          delay=int(float(field(b,"delay","0"))),count=int(field(b,"count","1")))
            if not field(b,"asset_kill"):expected["assetKill"]=""
            if not field(b,"target_kill"):expected["targetKill"]=""
            if a["type"]=="mission":
                expected["subtype"]={"patrol":0,"defend":8,"escort_freight":10}[field(b,"subtype")]
                # The runtime reads GetText(), not GetTitle(), for the script name.
                script=field(b,"text")
                if script:
                    script=Path(script).stem+".json"
                    assert (d/"Scripts"/script).exists(),script
                expected.update(message=script,title=script)
            if a["type"]=="intel":
                expected["subtype"]={"known":3,"secret":2,"reserve":1}[field(b,"subtype")]
            if a["type"] in ("zone","system","intel","marker"):
                expected.update(message=field(b,"text"),scene=field(b,"scene"),image=field(b,"image"),audio=field(b,"audio"))
            for k,v in expected.items():
                if a[k]!=v:
                    counts[k]=counts.get(k,0)+1
                    a[k]=v
            continue
        image=field(b,"image")
        scene=field(b,"scene") or scenes.get(image.lower(),"")
        if scene and scene.lower() not in scenes: print("Missing",n,scene)
        kind=field(b,"subtype")
        subtype="none attack defend move_to capture strategy campaign_start story campaign_end campaign_fail".split().index(kind)
        source=field(b,"source")
        message=a["message"]
        if n>2:
            txt=field(b,"file")
            message=field(b,"text")
            if txt:
                assert txt.lower().startswith("actions/") and txt.endswith(".txt"),txt
                files={p.name.lower():p for p in (d/"Actions").glob("*.txt")}
                content=files[Path(txt).name.lower()].read_bytes()
                try:message=content.decode("utf-8-sig")
                except UnicodeDecodeError:message=content.decode("cp1252")
                message=message.strip().replace("\r\n","\n").replace("\n","\\n")
        expected=dict(subtype=subtype,count=int(field(b,"count","1")),source="INTEL" if source=="SECURE" else source,
                      message=message,assetKill=a["assetKill"] if field(b,"asset_kill") else "",
                      targetKill=a["targetKill"] if field(b,"target_kill") else "",scene=scene,image=image,audio={350:"News_07_Research_Lab",375:"News_08_Renser_Accusation"}.get(a["id"],field(b,"audio")) if n==2 else field(b,"audio"),date=field(b,"date"),
                      delay=int(float(field(b,"delay","0"))),
                      requirement=[req(s) for s in re.findall(r'(?im)^\s*req\s*:\s*\{([^}]+)',b)])
        if n==3 and a["id"]==250:
            # A damaged or destroyed group must still receive its outcome dispatch.
            expected["requirement"]=[]
        if n==2 and a["id"] in (140,150,160,170,180):
            # Observe the cleared field, never remove mines via a news item.
            letter=chr(65+(a["id"]-140)//10)
            expected.update(targetKill="",message=f"Trellis Sector. Minefield {letter} has been cleared.",
                            date="")
            expected["requirement"][0].update(comp=0,score=1)
        if n==2 and a["id"]==555:
            # Dynamic combat owns Udel. A news event may observe losses, never cause them.
            expected.update(targetKill="",title="Kitts squadron neutralized",
                            message=(d/"Actions/11a-kitts.txt").read_text().strip().replace("\n","\\n"))
            test=expected["requirement"][0]
            assert (test["groupType"],test["groupId"])==(8,6)
            test.update(comp=0,score=1)
        for k,v in expected.items():
            if a[k]!=v:
                counts[k]=counts.get(k,0)+1
                a[k]=v
    for a in rows:
        if a["type"]!="event":continue
        if a["audio"]:
            assert (ROOT/f"Content/Audio/Vox/Scenes/{n:02}/{a['audio']}.uasset").exists(),a["audio"]
        if a["scene"]:
            assert (d/"Scenes"/(a["scene"]+".json")).exists(),a["scene"]
        assert a["subtype"] not in (8,9) or a["requirement"],a["id"]
        assert not a["message"].startswith("Actions/")
        if a["image"] not in ("","Empty","m0-mail-icon"):
            available={p.stem.lower() for p in (ROOT/f"Content/UI/Intel/{n:02}").glob("*.uasset")}
            assert a["image"].lower() in available,a["image"]
        assert all(not r["action"] or any(x["id"]==r["action"] for x in rows) for r in a["requirement"])
    events={a["id"]:a for a in rows if a["type"]=="event"}
    assert all(a["count"]==1 for a in events.values())
    if n==2:
        # Fixture for the same fleet-value comparisons consumed by CombatAction.
        def reached(event, values):
            return all(r["comp"]==0 and r["intel"]=="UNKNOWN" and
                       values.get((r["groupType"],r["groupId"]),10000)<r["score"]
                       for r in events[event]["requirement"])
        for event,required in ((200,5),(600,4)):
            targets=events[event]["requirement"]
            assert len(targets)==required
            values={(r["groupType"],r["groupId"]):r["score"]-1 for r in targets}
            assert reached(event,values)
            for key in values:
                partial=values.copy()
                partial[key]+=1
                partial[(8,99)]=0 # unrelated escort loss
                assert not reached(event,partial)
        assert not any(a["targetKill"].lower() in ("udel","udell") for a in rows)
        assert not events[555]["targetKill"] and not events[555]["assetKill"]
        assert events[555]["requirement"][0]["score"]==1
        assert events[700]["delay"]==19800 and events[700]["requirement"][0]["action"]==600
    print(n,len(events),"events",counts)
    align(d,rows,apply)
    if apply and counts:
        raw=f.read_bytes()
        for k in counts:
            values=iter(a[k] for a in rows)
            def emit(m):
                value=json.dumps(next(values),ensure_ascii=False,indent="\t")
                return m[1]+value.replace("\n","\n\t\t\t").encode()
            raw,c=re.subn(rb'("'+k.encode()+rb'"\s*:\s*)(?:\[[^\]]*\]|"(?:\\.|[^"\\])*"|\d+)',emit,raw)
            assert c==len(rows),(k,c,len(rows))
        assert json.loads(raw)==data
        f.write_bytes(raw)
    elif not apply:
        assert not counts

def align(d,rows,apply):
    events={}
    for a in rows:
        if a["type"]=="event" and a["scene"]:
            events.setdefault(a["scene"],[]).append(a)
    def start(scene):
        a=events[scene][0]
        if a["subtype"] in (8,9) or (not a["startAfter"] and (a["requirement"] or a["delay"])):
            return "" # conditional, never a wall-clock appointment
        t=a["startAfter"]
        return "%02d/%02d:%02d:%02d"%(1+t//86400,t//3600%24,t//60%60,t%60)
    for p in (d/"Scenes").glob("*.json"):
        if p.stem not in events:continue
        new=start(p.stem)
        if read(p)["startTime"]!=new:
            assert apply,(p,new)
            p.write_bytes(re.sub(rb'("startTime"\s*:\s*)"[^"]*"',lambda m:m[1]+b'"'+new.encode()+b'"',p.read_bytes(),count=1))
    f=d/"missions.json"
    missions=read(f)["rows"]
    if not missions:return
    values=iter(start(m["script"]) for m in missions)
    raw=f.read_bytes()
    fixed=re.sub(rb'("start"\s*:\s*)"[^"]*"',lambda m:m[1]+b'"'+next(values).encode()+b'"',raw)
    if fixed!=raw:
        assert apply
        f.write_bytes(fixed)
    for m in read(f)["rows"]:
        event=events[m["script"]][0]
        assert m["missionImage"].lower()==event["image"].lower()
        assert m["missionAudio"]==event["audio"],m["script"]

if __name__=="__main__":
    for n in range(2,6):audit(n,"--apply" in sys.argv)

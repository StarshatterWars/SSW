"""Generate display names without changing any save, mission ID or voice cue."""
from collections import Counter
import json
from pathlib import Path
import re
import sys

def generate(data):
    read=lambda path: json.loads(path.read_bytes())
    campaigns={}
    names={}
    schedule={}
    order={}
    def seconds(stamp):
        day,hour,minute,second=map(int,re.split(r"[/:]",stamp))
        assert day>=1 and hour<24 and minute<60 and second<60
        return ((day-1)*24+hour)*3600+minute*60+second
    for folder in sorted((data/"Campaigns").glob("[0-9][0-9]")):
        key=str(int(folder.name))
        name=read(folder/"campaign.json")["name"]
        campaigns[key]=name
        table=names[key]={}
        aliases={}
        times=schedule[key]={}
        legs=[]
        origin=seconds(read(folder/"campaign.json")["start"]) if int(key)>1 else 0
        for section in ("Story","Scenes","Templates"):
            for src in sorted((folder/section).glob("*.json")):
                item=read(src)
                title=item.get("missionName") or re.sub(r"^\d+-","",src.stem).replace("-"," ")
                ident=item.get("id") or item.get("missionId")
                if ident and section=="Story" and int(key)>1 and item.get("startTime"):
                    offset=seconds(item["startTime"])-origin
                    assert offset>=0 and str(ident) not in times
                    times[str(ident)]=offset
                    if ident not in (2291,3291,5291):
                        legs.append((item["storyUnlockScene"],ident))
                if ident:
                    table.setdefault(str(ident),title)
                    aliases[src.stem]=str(ident)
                table[src.stem]=title
        order[key]=[str(i) for _,i in sorted(legs)]
        floor=0
        for ident in order[key]:
            floor=times[ident]=max(floor,times[ident])
        for row in read(folder/"missions.json")["rows"]:
            if row["name"]: table[str(row["id"])]=row["name"]
        for ident,title in list(table.items()):
            if re.fullmatch(r"Campaign(?: \d+)? (Defeat|Victory)", title):
                table[ident]=name+" "+title.split()[-1]
        counts=Counter(v for k,v in table.items() if k.isdigit())
        for ident in sorted(k for k in table if k.isdigit()):
            if counts[table[ident]]>1:
                table[ident]+=f" ({ident})"
        for alias,ident in aliases.items():
            table[alias]=table[ident]
    jobs=read(data/"Agents"/"dynamic_jobs.json")["Jobs"]
    duplicates=Counter(j["Title"] for j in jobs)
    dynamic={}
    for job in jobs:
        title=job["Title"]
        if duplicates[title]>1: title+=" â€” "+job.get("Empire","Independent")
        if title in dynamic.values(): title+=" / "+job["Id"]
        dynamic[job["Id"]]=title
    assert len(set(dynamic.values()))==len(jobs)
    return dict(campaigns=campaigns,missions=names,jobs=dynamic,missionStartSeconds=schedule,missionOrder=order)

if __name__=="__main__":
    root=Path(__file__).resolve().parents[1]/"Content/GameData"
    target=root/"Agents/mission_titles.json"
    text=json.dumps(generate(root),indent=2,ensure_ascii=False)+"\n"
    if "--check" in sys.argv:
        assert target.read_text(encoding="utf8")==text
    else:
        target.write_bytes(text.encode())

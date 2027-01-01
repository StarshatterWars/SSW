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
    for folder in sorted((data/"Campaigns").glob("[0-9][0-9]")):
        key=str(int(folder.name))
        name=read(folder/"campaign.json")["name"]
        campaigns[key]=name
        table=names[key]={}
        aliases={}
        for section in ("Story","Scenes","Templates"):
            for src in sorted((folder/section).glob("*.json")):
                item=read(src)
                title=item.get("missionName") or re.sub(r"^\d+-","",src.stem).replace("-"," ")
                ident=item.get("id") or item.get("missionId")
                if ident:
                    table.setdefault(str(ident),title)
                    aliases[src.stem]=str(ident)
                table[src.stem]=title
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
    return dict(campaigns=campaigns,missions=names,jobs=dynamic)

if __name__=="__main__":
    root=Path(__file__).resolve().parents[1]/"Content/GameData"
    target=root/"Agents/mission_titles.json"
    text=json.dumps(generate(root),indent=2,ensure_ascii=False)+"\n"
    if "--check" in sys.argv:
        assert target.read_text(encoding="utf8")==text
    else:
        target.write_bytes(text.encode())

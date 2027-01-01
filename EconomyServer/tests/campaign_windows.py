"""Check action times against each individual original campaign.def block."""
import json
from pathlib import Path
import re
import sys

root = Path(__file__).resolve().parents[2]
def seconds(value):
    day, hour, minute, second = map(int, re.split("[/:]", value))
    if day < 1 or hour >= 24 or minute >= 60 or second >= 60:
        raise ValueError(value)
    return ((day-1)*24+hour)*3600+minute*60+second

def audit(number, apply):
    source = root/f"ArtSource/LegacyData/Campaigns/{number:02}/campaign.def"
    text = re.sub(r'//[^\n]*|/\*.*?\*/','',source.read_text(encoding="latin1"),flags=re.S)
    blocks = re.split(r'(?im)^\s*action\s*:\s*\{',text)[1:]
    target = root/f"Content/GameData/Campaigns/{number:02}/actions.json"
    raw = target.read_bytes()
    rows = json.loads(raw)["actions"]
    assert len(blocks)==len(rows)
    changes = 0
    for block,row in zip(blocks,rows):
        assert int(re.search(r'\bid\s*:\s*(\d+)',block)[1])==row["id"]
        times = dict(re.findall(r'(?im)^\s*(before|after)\s*:\s*"([^"]+)"',block))
        for field in ("after","before"):
            value=seconds(times[field]) if field in times else 0
            # After Nightfall's opening broadcast, allow five minutes before Tiger Bay.
            if number==5 and row["id"]==20 and field=="after" and not value:
                value=300
            # Clearance reports follow actual mission results in any order.
            if number==2 and row["id"] in (140,150,160,170,180):
                value=0
            key="start"+field.title()
            changes+=row[key]!=value
            row[key]=value
        assert not row["startBefore"] or row["startAfter"]<=row["startBefore"], (number,row["id"],times)
    print(number,len(rows),"actions,",changes,"time fields differ")
    if apply and changes:
        for name in ("startBefore","startAfter"):
            values=iter(row[name] for row in rows)
            raw,count=re.subn(rb'("'+name.encode()+rb'"\s*:\s*)\d+',lambda m:m[1]+str(next(values)).encode(),raw)
            assert count==len(rows)
        assert json.loads(raw)["actions"]==rows
        target.write_bytes(raw)
    else:
        assert not changes

if __name__=="__main__":
    for i in range(2,6):
        audit(i,"--apply" in sys.argv)

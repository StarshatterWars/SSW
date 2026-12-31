"""Linux operator maintenance for a single universe. No writes to gameplay files."""
from datetime import datetime, timezone
import gzip
import json
import os
from pathlib import Path
import re
import shutil
import sqlite3
import sys

def process(root, now):
    world = (root/'economy.json.live').read_text().strip()
    if not re.fullmatch('[0-9a-fA-F]{32,64}', world):
        raise ValueError('Missing world identity')
    store = root/'retention'/world
    store.mkdir(parents=True, exist_ok=True)
    db = sqlite3.connect(store/'reports.sqlite')
    db.executescript("""
    CREATE TABLE IF NOT EXISTS cursor(seq INTEGER PRIMARY KEY);
    INSERT INTO cursor SELECT 0 WHERE NOT EXISTS (SELECT 1 FROM cursor);
    CREATE TABLE IF NOT EXISTS detail(seq INTEGER PRIMARY KEY, utc INTEGER, data TEXT);
    CREATE INDEX IF NOT EXISTS expiry ON detail(utc);
    CREATE TABLE IF NOT EXISTS totals(period TEXT, kind TEXT, outcome TEXT, records INTEGER,
        credits INTEGER, PRIMARY KEY(period,kind,outcome));
    """)
    with db:
        db.execute("BEGIN IMMEDIATE")
        last, = db.execute('SELECT seq FROM cursor').fetchone()
        paths = sorted((root/'npc-reports').glob('[0-9]*.json'), key=lambda p:int(p.stem))
        for path in paths:
            packet = json.loads(path.read_bytes())
            if packet['world'] != world or packet['rows'][-1]['seq'] != int(path.stem):
                raise ValueError('Unexpected report batch')
            for item in packet['rows']:
                seq = item['seq']
                if seq <= last:
                    continue
                if seq != last+1:
                    raise ValueError(f'Missing report after {last}')
                last = seq
                stamp = item['utc']
                day = datetime.fromtimestamp(stamp,timezone.utc).date().isoformat()
                row = item['row']
                amount = row['credits'] if row['status']=='Delivered' else 0
                db.execute('INSERT INTO detail VALUES(?,?,?)',(seq,stamp,json.dumps(item,separators=(',',':'))))
                for period in (day, day[:7]):
                    db.execute("""INSERT INTO totals VALUES(?,?,?,1,?)
                        ON CONFLICT(period,kind,outcome) DO UPDATE SET
                        records=records+1,credits=credits+excluded.credits""",
                        (period,item['kind'],row['status'],amount))
        db.execute('UPDATE cursor SET seq=?',(last,))
        db.execute('DELETE FROM detail WHERE utc <= ?', (now-7*86400,))
        db.execute("DELETE FROM totals WHERE length(period)=10 AND period<=date(?,'unixepoch','-90 days')",(now,))
    db.close()
    for path in paths:
        path.unlink(missing_ok=True)
    date = datetime.fromtimestamp(now,timezone.utc)
    # A checkpoint is replaced atomically. One open descriptor pins one revision.
    for kind,tag,count in [('day',date.strftime('%Y-%m-%d'),7),('week',date.strftime('%G-W%V'),4)]:
        archive = store/f'{kind}-{tag}.json.gz'
        if not archive.exists():
            tmp = archive.with_suffix('.pending')
            with (root/'economy.json').open('rb') as src, gzip.open(tmp,'wb',compresslevel=1) as out:
                shutil.copyfileobj(src,out)
            with gzip.open(tmp,'rb') as src:
                while src.read(1024*1024):
                    pass
            tmp.replace(archive)
        for old in sorted(store.glob(kind+'-*.json.gz'), reverse=True)[count:]:
            old.unlink()

if __name__ == '__main__':
    os.umask(0o077)
    process(Path(sys.argv[1]),int(datetime.now(timezone.utc).timestamp()))

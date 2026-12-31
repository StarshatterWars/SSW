"""Emit only public catalog counts and aggregate operational statistics via SSH."""
import json
from pathlib import Path
import sqlite3
from urllib.request import urlopen

def report(root, s):
    keys = ['lastDailySweepUtc','lastDailySweepRemoved','serverUtc','online','revision','checkpointReady','checkpointBytes','inventories',
            'outstandingFreight','deliveredFreight','activeJobs','completedJobs','facilities',
            'goods','marketSeries','mines','recipes','npcAuthorityActive','uptimeSeconds']
    data = {k:s[k] for k in keys}
    data['catalog'] = {k:s['catalog'][k] for k in
                       ('systems','regions','farcasters','sites','formations','asteroidFields')}
    store = root/'retention'/(root/'economy.json.live').read_text().strip()
    data['dailyBackups'] = len(list(store.glob('day-*.gz')))
    data['weeklyBackups'] = len(list(store.glob('week-*.gz')))
    data['pendingBatches'] = len(list((root/'npc-reports').glob('*.json')))
    data['history'] = []
    db = store/'reports.sqlite'
    if db.is_file():
        conn = sqlite3.connect(db.as_uri()+'?mode=ro',uri=True)
        data['history'] = conn.execute('SELECT period,kind,outcome,records,credits FROM totals ORDER BY period DESC,kind,outcome').fetchall()
        data['details'] = conn.execute('SELECT count(*) FROM detail').fetchone()[0]
        conn.close()
    return dict(format='ssw-admin-1',snapshot=data)

if __name__=='__main__':
    with urlopen('http://127.0.0.1:17881/status',timeout=8) as response:
        print(json.dumps(report(Path('/var/lib/ssw-economy/live'),json.load(response))))

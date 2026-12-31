"""Read-only operational snapshot for SSH and the private dashboard."""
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

def publish(destination, packet):
    # The web process can read only this projection, never the save or its keys.
    from tempfile import NamedTemporaryFile
    with NamedTemporaryFile(dir=destination.parent, delete=False, mode="w") as stream:
        temp = Path(stream.name)
        try:
            json.dump(packet, stream, allow_nan=False)
            stream.flush()
            temp.chmod(0o640)
            temp.replace(destination)
        finally:
            temp.unlink(missing_ok=True)

if __name__=='__main__':
    import argparse
    parser = argparse.ArgumentParser()
    parser.add_argument('--publish', type=Path)
    args = parser.parse_args()
    with urlopen('http://127.0.0.1:17881/status',timeout=8) as response:
        packet = report(Path('/var/lib/ssw-economy/live'),json.load(response))
    if args.publish:
        publish(args.publish,packet)
    else:
        print(json.dumps(packet))

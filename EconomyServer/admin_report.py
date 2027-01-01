"""Read-only operational snapshot for SSH and the private dashboard."""
import json
import re
from pathlib import Path
import sqlite3
from urllib.request import Request, build_opener, ProxyHandler, HTTPRedirectHandler


class NoRedirect(HTTPRedirectHandler):
    def redirect_request(self, *args):
        return None


def collect(root, port=17881):
    http = build_opener(ProxyHandler({}), NoRedirect())
    base = f"http://127.0.0.1:{port}"
    with http.open(base+"/status", timeout=5) as response:
        packet = report(root, json.load(response))
    request = Request(base+"/v1/ops/roster", headers={
        "X-SSW-Authority": (root/"authority.key").read_text().strip(),
        "X-SSW-Regional": (root/"regional.key").read_text().strip()})
    with http.open(request, timeout=4) as response:
        roster = json.load(response)
    # Private display names only. Never expose save paths, external IDs or balances.
    names = {}
    for path in (root / "pilots").glob("*.json"):
        if path.is_symlink() or len(path.stem) != 32:
            continue
        try:
            pilot = json.loads(path.read_bytes())
            name = pilot.get("career", {}).get("name", "")
            if isinstance(name, str) and not re.search(r"[a-fA-F0-9]{32}|@", name):
                names[pilot["reference"]] = " ".join(name.split())[:64]
        except (OSError, ValueError, KeyError, AttributeError):
            continue
    for row in roster["Pilots"]:
        if len(row) == 12:
            row.append(names.get(row[1], ""))
    packet["snapshot"]["roster"] = {key: roster[key] for key in
        ("Systems","Regions","Groups","Ships","Sites","Agents","Fields","Rocks","Farcasters","Skills","Training","Items","Recipes","Blueprints","Production","Pilots","Missions","Aircrew")}
    return packet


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
    packet = collect(Path("/var/lib/ssw-economy/live"))
    if args.publish:
        publish(args.publish,packet)
    else:
        print(json.dumps(packet))

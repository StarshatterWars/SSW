"""Read-only operational snapshot for SSH and the private dashboard."""
import json
import re
from pathlib import Path
import sqlite3
from urllib.request import Request, build_opener, ProxyHandler, HTTPRedirectHandler


class NoRedirect(HTTPRedirectHandler):
    def redirect_request(self, *args):
        return None


def active_freight(http, base, headers, world):
    query = {"action": "freight_lookup", "window": "active"}
    rows = {}
    while True:
        req = Request(base+"/v1/commands", json.dumps(query).encode(),
                      {**headers, "Content-Type": "application/json"})
        with http.open(req, timeout=2) as response:
            page = json.load(response)
        if world and page["worldId"] != world:
            raise ValueError("Different universe")
        for raw in page["journeys"]:
            t = {k.lower(): v for k, v in raw.items()}
            if t["phase"] not in ("Loading", "Traveling", "Blocked"):
                continue
            rows[t["nativeid"]] = [t["nativeid"], t["phase"], t.get("shipname", ""),
                t["sourceinventory"], t["destinationinventory"], t["item"], t["quantity"],
                round(t["quantity"] * t["unittonnes"], 2),
                round(t["remaining"]) if t["phase"] != "Blocked" else "-",
                " > ".join(t["serverroute"])]
        cursor = page["cursor"]
        if not cursor:
            return list(rows.values())
        if cursor < 0 or ("cursor" in query and cursor >= query["cursor"]):
            raise ValueError("Freight cursor did not advance")
        query["cursor"] = cursor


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
        ("Systems","Planets","Regions","Groups","Ships","Sites","Agents","Fields","Rocks","Farcasters","Skills","Training","Items","Recipes","Blueprints","Production","Pilots","Campaigns","Missions","Aircrew")}
    try:
        packet["snapshot"]["roster"]["Freight"] = active_freight(http, base, request.headers, roster.get("worldId"))
    except (OSError, ValueError, TypeError, KeyError, AttributeError):
        pass  # The dashboard distinguishes a failed lookup from an empty list.
    # Public announcements have no run identifier. Keep them separate from private roster rows.
    try:
        with http.open(base+"/campaign-starts", timeout=1) as response:
            schedule = json.load(response)
        packet["snapshot"]["highlandStarts"] = sorted({
            row["startsAtUtc"] for row in schedule["starts"]
            if row.get("campaignId") == "2" and type(row.get("startsAtUtc")) is int
            and schedule["nowUtc"] < row["startsAtUtc"] < 253402300800
        })
    except (OSError, ValueError, KeyError, TypeError, AttributeError):
        pass  # Keep roster monitoring available if the optional schedule fails.
    definitions = Request(base+"/v1/universe/definitions", headers=request.headers)
    with http.open(definitions, timeout=5) as response:
        tables = json.load(response)
    if "worldId" in roster and tables["worldId"] != roster["worldId"]:
        raise ValueError("Different universe")
    packet["snapshot"]["roster"].update(catalog_rows(tables))
    return packet


def catalog_rows(data):
    """Allowlisted public fields only. Never publish raw session definitions."""
    navies = (("Alliance","Awards/awards"), ("Marakan","Awards/marakan"))
    equipment = data["components"]["Systems/sys"]
    prices = data["commerce"]
    mine = data["mining"]
    stores = data["weapons"]["Ships/missile_stores"]
    return {
        "Ship fits": [[f["Name"], f["BaseGrade"], [f"{k} {v}" for k,v in f["Grades"].items()] or ["Standard"]]
                      for f in data["shipFits"]["Ships/default_fits"]],
        "Ranks": [[r["name"], navy, r["abrv"], r["rankId"], r["totalPoints"]]
                  for navy,key in navies for r in data["awards"][key]["ranks"]],
        "Awards": [[r["name"], navy, r["medalId"], r["minRank"], r["totalPoints"]]
                   for navy,key in navies for r in data["awards"][key]["medals"]],
        "Components": [[p["Name"], system["Name"], p["BaseCost"], p["RepairTime"], p["ReplaceTime"]]
                       for system in equipment["Systems"] for p in system["Components"]],
        "Grades": [[g["Level"], g["PerformanceMultiplier"], g["PowerDemandMultiplier"], g["PriceMultiplier"]]
                   for g in equipment["ComponentGrades"]],
        "Weapons": [[r["Name"], r["Row"], r["Group"], r["Kind"], r["Type"]] for r in data["weapons"]["Weapons/wep"]],
        "Magazines": [["Carrier",stores["CarrierRoundsPerType"]],["Station",stores["StationRoundsPerType"]],
                      *[list(pair) for pair in stores["DesignOverrides"].items()]],
        "Mining": [[r["DisplayName"],"Crystal", r["Id"], r["YieldMultiplier"]] for r in mine["Cargo/mining_crystals"]]
                  + [[r["ShipDesign"],"Drone bay","Bays",r["BayCount"]] for r in mine["Cargo/mining_drones"]]
                  + [[r["ShipDesign"],"Fitting","Service life (t)",r["ServiceLifeTonnes"]] for r in mine["Cargo/mining_fittings"]],
        "Services": [[r["name"],r["services"]] for r in data["services"]["Production/station_services"]["profiles"]],
        "Repairs": [[k,v] for k,v in data["services"]["Production/fleet_repairs"].items() if isinstance(v,(int,float)) and k!="schemaVersion"],
        "Guilds": [[r["DisplayName"],r["Kind"],r["Empire"],r["MinimumRank"]] for r in data["guilds"]["Guilds/guilds"]],
        "Shop": [[r["Name"],r["Group"],r["Id"],r["PriceCredits"]] for k in ("Ships/store_clothing","Ships/store_equipment") for r in prices[k]["Items"]]
    }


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

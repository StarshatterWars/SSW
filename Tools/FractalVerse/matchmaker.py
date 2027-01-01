"""Freeverse admissions and tactical authority. No client-supplied fleet data."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import signal
import socket
import time
import uuid

from region_pool import Pool, Universe, publish

SIDES = {"Terellian": 1, "Marakan": 2, "Dantari": 3}
GROUPS = {"CARRIER_GROUP", "BATTLE_GROUP", "DESTROYER_SQUADRON"}


class Battle:
    def __init__(self, worker, service, policy):
        self.worker = worker
        self.service = service
        self.policy = policy
        self.session = str(uuid.uuid4())
        self.fleets = {}
        self.started = self.ready = self.closing = self.done = False
        self.next_save = self.serial = 0
        self.pending = {}
        self.idle = None

    def command(self, action, row, **extras):
        # Retry the exact same payload after ambiguous HTTP failures.
        key = (action, row["id"], row["version"])
        body = self.pending.setdefault(key, dict(action=action, worldId=self.service.world,
                    id=str(uuid.uuid4()), formationId=row["id"], worker=self.worker.instance,
                    region=self.worker.region, version=row["version"], **extras))
        result = self.service.read("/v1/commands", body)["formation"]
        if result["id"] != row["id"] or result["version"] != row["version"]+1:
            raise ValueError("wrong formation acknowledgement")
        self.pending.pop(key)
        print(action, row["id"], result["version"], result["owner"], flush=True)
        return result

    def acquire(self):
        region = self.worker.region
        view = self.service.read("/v1/commands", dict(action="fleet_view",
                                 worldId=self.service.world, region=region))
        if view["worldId"] != self.service.world:
            raise ValueError("wrong world")
        rows = [f for f in view["near"] if f["hulls"] and not f["reserve"] and f["order"]=="hold"
                and f["id"].split("/")[1] in GROUPS and f["empire"] in SIDES
                and (self.policy is None or f["id"] in self.policy)]
        # Wait for all foreign leases before taking any of the screen.
        if any(r["owner"]!="universe" and r["worker"]!=self.worker.instance
               and r["expires"]>time.time() for r in rows):
            return
        self.fleets.clear()
        for row in rows:
            if row.get("worker")==self.worker.instance and row.get("expires",0)<=time.time():
                self.worker.stop()
                return
            if row.get("worker") != self.worker.instance:
                row = self.command("handoff", row, recover=row["owner"]!="universe")
            if row["owner"]=="pending":
                row = self.command("accept_handoff", row)
            if row["owner"]!="regional" or row["worker"]!=self.worker.instance:
                raise ValueError("lease not acknowledged")
            self.fleets[row["id"]] = row
        self.started = True
        self.deploy()

    def deploy(self):
        self.serial += 1
        rows = [dict(r, side=SIDES[r["empire"]]) for r in self.fleets.values()]
        publish(self.worker.world/"deployment.json",
                dict(instance=self.worker.instance, session=self.session, serial=self.serial,
                     until=min([time.time()+100]+[r["expires"] for r in rows]),
                     close=self.closing, formations=rows))

    def step(self, occupied, grace):
        now = time.monotonic()
        if self.done:
            return
        if not self.started:
            self.acquire()
            return
        if occupied:
            self.idle = None
        elif self.idle is None:
            self.idle = now
        if not self.closing and self.idle is not None and now-self.idle >= grace:
            self.closing = True
            self.ready = False
            self.deploy()
        path = self.worker.world/"combat.json"
        if not path.exists():
            return
        reply = json.loads(path.read_bytes())
        if (reply["instance"],reply["session"],reply["serial"]) != (
                self.worker.instance,self.session,self.serial):
            return
        if self.closing and not reply["close"]:
            return
        if self.ready and now < self.next_save:
            return
        if not self.closing and time.time()-path.stat().st_mtime > 8:
            raise ValueError("stale combat snapshot")
        results = reply["formations"]
        if not self.fleets.keys() <= {r["id"] for r in results}:
            raise ValueError("missing formation")
        for result in results:
            row = self.fleets.get(result["id"])
            if row is None or result["version"] != row["version"]:
                continue  # Already acknowledged part of a multi-formation batch.
            for hull in result["hulls"].values():
                for field in ("ammo","cargo"):
                    for item,count in hull[field].items():
                        if not 0 <= count <= 1000000000 or int(count)!=count:
                            raise ValueError("invalid inventory")
                        hull[field][item] = int(count)
            new = self.command("return_fleet" if self.closing else "combat_checkpoint", row,
                               hulls=result["hulls"], positionM=result["positionM"])
            if new["owner"]=="universe":
                del self.fleets[row["id"]]
            else:
                self.fleets[row["id"]] = new
        if self.closing:
            self.done = not self.fleets
            return
        self.ready = True
        self.next_save = now + 15
        self.deploy()


def pilot_mail(worker, service):
    """Only the server world directory is trusted. No pilot fields from the launcher."""
    for path in worker.world.glob("pilot-*.request"):
        if not re.fullmatch(r"pilot-[a-f0-9]{32}", path.stem):
            continue
        reply = path.with_suffix(".response")
        response = "denied"
        try:
            if path.stat().st_size > 16*1024*1024:
                raise ValueError("Oversized pilot registration")
            body = json.loads(path.read_bytes().decode("utf-8-sig"))
            if body.pop("instance") != worker.instance:
                path.unlink(missing_ok=True)
                continue
            expected = body.pop("expectedDigest", "")
            body["worldId"] = service.world
            if body["action"] == "migrate":
                bundle = body["bundle"]
                files = bundle["files"]
                summary = "".join(k+":"+files[k].upper()+"\n" for k in sorted(files))
                if hashlib.sha1(summary.encode()).hexdigest() != bundle["sourceDigest"].lower():
                    raise ValueError("Migration manifest changed")
                bundle["sourceDigest"] = bundle["sourceDigest"].lower()
                bundle["files"] = {k:v.lower() for k,v in files.items()}
            result = service.read("/v1/universe/pilot",body)
            ok = result["ok"] and all(result[k]==body[k] for k in ("principal","authorityId","worldId"))
            if body["action"]=="lookup":
                ok = ok and result["found"] and result["record"].get("sourceDigest","")==expected
            if ok:
                response = (json.dumps(result) if body["action"] in ("acquire","sync","release")
                            else path.stem[6:])
        except (OSError, ValueError, KeyError, TypeError, AttributeError):
            pass
        path.unlink(missing_ok=True)
        tmp = path.with_suffix(".ack")
        tmp.write_text(response)
        tmp.replace(reply)


class MatchPool(Pool):
    def options(self, region):
        return (*self.pilot_options,"-SSWManagedFleet", "-SSWFreeverseWorker", f'-SSWFreeverseCatalog="{self.catalog}"')

    def __init__(self, binary, adapter, root, service, policies, **options):
        policy = options.pop("pilot_policy","existing")
        self.pilot_options = ("-SSWUniversePilots",) + {
            "existing": (), "register": ("-FractalVerseAllowNewPilot",),
            "migrate": ("-FractalVerseImportLegacyPilots",)
        }[policy]
        if options.pop("verify_eos",False) is True:
            self.pilot_options += ("-SSWVerifyEOS",)
        super().__init__(binary, adapter, root, service.world, **options)
        envelope = service.read("/v1/universe/catalog")
        payload = envelope["payload"].encode("utf-8")
        checksum = 14695981039346656037
        for byte in payload:
            checksum = ((checksum ^ byte) * 1099511628211) & 0xffffffffffffffff
        if (envelope.get("schema") != 1 or envelope.get("worldId") != self.world or
                envelope.get("checksum") != f"{checksum:016x}"):
            raise ValueError("invalid launcher catalog checksum or world")
        data = json.loads(payload)
        if (data.get("worldId") != self.world or not data.get("agents") or not data.get("oob")
                or not all(re.fullmatch("[A-Za-z0-9_-]{1,64}", name) for name in data["oob"])):
            raise ValueError("incomplete Freeverse catalog")
        skill_files = ("skills","skillbooks","advanced_skillbooks","training")
        skills = data.get("skills",{})
        if (set(skills)!=set(skill_files) or len(skills["training"]["LevelSeconds"])!=10
                or not skills["skills"]):
            raise ValueError("incomplete skill catalog")
        ids = {r["SkillTypeID"] for r in skills["skills"]}
        for section in skill_files[:3]:
            if len(skills[section])!=len(ids) or {r["SkillTypeID"] for r in skills[section]}!=ids:
                raise ValueError("inconsistent skill book catalog")
        files = ("Cargo/cargo","Cargo/recipes","Production/facilities","Production/factories",
                 "Production/blueprints","Production/blueprint_services")
        production = data.get("production",{})
        if set(production)!=set(files) or not all(production.values()):
            raise ValueError("incomplete production catalog")
        domains={'ships': ['Ships/ships'], 'galaxy': ['Galaxy/galaxy'], 'shipFits': ['Ships/default_fits'], 'awards': ['Awards/awards', 'Awards/marakan'], 'components': ['Systems/sys'], 'weapons': ['Weapons/wep', 'Ships/missile_stores'], 'mining': ['Cargo/mining_crystals', 'Cargo/mining_drones', 'Cargo/mining_fittings'], 'services': ['Production/fleet_repairs', 'Production/station_services'], 'guilds': ['Guilds/guilds'], 'commerce': ['Cargo/credit_pricing', 'Ships/store_clothing', 'Ships/store_equipment']}
        reference={}
        for domain,names in domains.items():
            tables=data[domain]
            if set(tables)!=set(names) or not all(tables.values()):
                raise ValueError("incomplete "+domain+" catalog")
            reference.update(tables)
        for name in ("Awards/awards","Awards/marakan","Systems/sys"):
            table=reference.get(name,{})
            if name=="Systems/sys":
                if len(table.get("ComponentGrades",[]))!=5 or not table.get("Systems") or not table.get("Subcomponents"):
                    raise ValueError("incomplete components")
            elif not table.get("ranks") or not table.get("medals"):
                raise ValueError("incomplete rank and medal catalog")
        self.catalog = root/"catalog"
        for name in reference:
            target=self.catalog/(name+".json")
            target.parent.mkdir(parents=True,exist_ok=True)
            publish(target,reference[name])
        for file in files:
            target = self.catalog/(file+".json")
            target.parent.mkdir(parents=True,exist_ok=True)
            publish(target,production[file])
        (self.catalog/"Skills").mkdir(parents=True,exist_ok=True)
        for name in skill_files:
            publish(self.catalog/"Skills"/(name+".json"),skills[name])
        navies = self.catalog/"Campaigns/OOB"
        navies.mkdir(parents=True,exist_ok=True)
        (self.catalog/"Agents").mkdir(exist_ok=True)
        for name,rows in data["oob"].items():
            publish(navies/(name+".json"),rows)
        for old in navies.glob("*.json"):
            if old.stem not in data["oob"]:
                old.unlink()
        publish(self.catalog/"Agents/agents.json",data["agents"])
        publish(self.catalog/"definitions.json",data)
        publish(self.catalog/"verified.json",envelope)
        self.capacity = len(self.ports)
        self.service, self.policies = service, policies
        self.battles = {}
        self.drain = self.grace
        self.grace = 0  # Battle keeps its lease through the idle grace period.

    def close(self):
        # Keep processing final releases until workers finish. Calling stop()
        # synchronously here would strand their outgoing checkpoints.
        publish(self.routes,{})
        for worker in self.workers.values():
            if worker.proc.poll() is None:
                (worker.world/"shutdown.request").write_text(worker.instance)
        deadline=time.monotonic()+14
        try:
            while time.monotonic()<deadline:
                active=[w for w in self.workers.values() if w.proc.poll() is None]
                if not active:
                    break
                for worker in active:
                    pilot_mail(worker,self.service)
                time.sleep(.1)
        finally:
            super().close()

    def match(self, names):
        admit, keep, leases = set(), set(), {}
        for name, w in list(self.workers.items()):
            state = w.heartbeat() if w.proc.poll() is None else None
            battle = self.battles.get(name)
            if not state:
                if w.proc.poll() is not None and battle and not battle.done:
                    keep.add(name)
                continue
            pilot_mail(w,self.service)
            if not battle or battle.worker != w:
                battle = self.battles[name] = Battle(w,self.service,self.policies[name])
            try:
                battle.step(name in names or state["connectedClients"]>0, self.drain)
            except (OSError,ValueError,KeyError) as exc:
                print("lease unavailable",name,exc,flush=True)
                continue
            leases[name] = not battle.done
            if battle.ready and name in names:
                admit.add(name)
        # A new request during drain waits for the next instance.
        need = (names | keep | {n for n,b in self.battles.items() if not b.done}) - self.workers.keys()
        for name in need:
            self.service.leased(name)  # validate catalog and authority
        return self.reconcile(need | admit, leases)


class Broker:
    """A local connection reserves a seat until its launcher bridge exits."""
    def __init__(self, pool):
        self.pool = pool
        self.path = pool.root/"match.sock"
        self.path.unlink(missing_ok=True)
        self.sock = socket.socket(socket.AF_UNIX)
        self.sock.bind(str(self.path))
        self.sock.listen(64)
        self.sock.setblocking(False)
        self.clients = {}

    def drop(self, client):
        client.close()
        self.clients.pop(client)

    def poll(self):
        while len(self.clients)<64*self.pool.capacity:
            try:
                client,_ = self.sock.accept()
            except BlockingIOError:
                break
            client.setblocking(False)
            self.clients[client] = dict(data=b"",start=time.monotonic(),region=None,instance=None)
        for client, c in list(self.clients.items()):
            try:
                data = client.recv(512)
                if not data or c["region"]:
                    self.drop(client)
                    continue
                c["data"] += data
                if len(c["data"])>512:
                    raise ValueError()
                if b"\n" in c["data"]:
                    req = json.loads(c["data"])
                    name = req["region"]
                    if (req["worldId"] != self.pool.world or name not in self.pool.policies
                            or sum(v["region"]==name for v in self.clients.values())>=64):
                        raise ValueError()
                    c["region"] = name
            except BlockingIOError:
                if not c["region"] and time.monotonic()-c["start"]>5:
                    self.drop(client)
            except (OSError,ValueError,KeyError,TypeError):
                self.drop(client)
        routes = self.pool.match({c["region"] for c in self.clients.values() if c["region"]})
        for client,c in list(self.clients.items()):
            route = routes.get(c["region"])
            if c["instance"]:
                if not route or c["instance"]!=route["instance"]:
                    self.drop(client)
            elif route:
                try:
                    client.sendall(json.dumps(route).encode()+b"\n")
                    c["instance"] = route["instance"]
                except OSError:
                    self.drop(client)
            elif time.monotonic()-c["start"]>240:
                self.drop(client)

    def close(self):
        for client in list(self.clients):
            self.drop(client)
        self.sock.close()
        self.path.unlink(missing_ok=True)


def main():
    os.umask(0o077)
    parser = argparse.ArgumentParser()
    for key in ("binary","adapter","root","config"):
        parser.add_argument(key,type=Path)
    args = parser.parse_args()
    config = json.loads(args.config.read_bytes())
    service = Universe(args.adapter.resolve())
    policies = config["regions"]
    if config["worldId"]!=service.world or not policies:
        raise ValueError("Invalid matchmaking configuration")
    for name, ids in policies.items():
        if not isinstance(name,str) or not name or any(ch in name for ch in '"\r\n\\') or (
                ids is not None and (not isinstance(ids,list) or not all(isinstance(i,str) for i in ids))):
            raise ValueError("Invalid region policy")
        service.leased(name)
    pool = MatchPool(args.binary.resolve(),args.adapter.resolve(),args.root.resolve(),service,policies,
                     pilot_policy=config.get("pilotPolicy","existing"),verify_eos=config.get("verifyEOS",False),
                     first=config.get("first",17900),capacity=config.get("capacity",4),grace=config.get("grace",60))
    broker = Broker(pool)
    stopping = False
    def drain(*_):
        nonlocal stopping
        stopping = True
    signal.signal(signal.SIGTERM,drain)
    signal.signal(signal.SIGINT,drain)
    try:
        while not stopping:
            try:
                broker.poll()
            except (OSError,ValueError,KeyError) as exc:
                publish(pool.routes,{})
                print("matchmaking paused",exc,flush=True)
            time.sleep(.5)
    finally:
        broker.close()
        pool.drain = 0
        deadline = time.monotonic()+12
        try:
            while time.monotonic()<deadline and any(not b.done for b in pool.battles.values()):
                if any(w.proc.poll() is not None for w in pool.workers.values()):
                    break
                pool.match(set())
                time.sleep(.5)
        finally:
            pool.close()


if __name__=="__main__":
    main()

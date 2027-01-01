"""Loopback Linux tactical workers. One private pool per universe adapter."""
import argparse
import fcntl
import hashlib
import json
import os
from pathlib import Path
import re
import signal
import socket
import subprocess
import time
import urllib.request
import uuid


def publish(path, value):
    tmp = path.with_suffix(".pending")
    tmp.write_text(json.dumps(value))
    tmp.replace(path)


class Worker:
    def __init__(self, binary, adapter, folder, region, port, options=()):
        self.region, self.port = region, port
        self.instance = str(uuid.uuid4())
        self.folder = folder
        self.world = folder / "world"
        self.world.mkdir(parents=True, exist_ok=True)
        self.started = time.monotonic()
        self.idle = self.retiring = None
        self.ready = False
        self.log = folder / "server.log"
        # A previous run may have listened on the same port.
        if self.log.exists():
            self.log.replace(folder / "previous.log")
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
            sock.bind(("127.0.0.1", port))
        identity = [] if "-SSWVerifyEOS" in options else [
            "-NoEOS", "-ini:Engine:[OnlineSubsystem]:DefaultPlatformService=NULL",
            "-ini:Engine:[OnlineSubsystemEOS]:bEnabled=false"]
        args = [binary, "/Game/Maps/Transition?game=/Script/StarshatterWars.FractalVerseGameMode",
                "-server", "-SSWFractalVerseServer", "-MULTIHOME=127.0.0.1", f"-port={port}",
                "-unattended", "-nosound", "-NullRHI", "-SSWLogging", f"-abslog={self.log}",
                f"-UserDir={folder}/user", f"-FractalVerseSaveDir={self.world}",
                *identity, "-NoSteam", "-NoAnalytics", f"-SSWServicesConfig={adapter}/services.json",
                f"-SSWEconomyStateDir={adapter}", f"-FractalVerseInstance={self.instance}",
                f'-FractalVerseRegion="{region}"', *options]
        with (folder / "console.log").open("wb") as output:
            self.proc = subprocess.Popen(args, cwd=binary.parent, stdout=output,
                                         stderr=subprocess.STDOUT,
                                         env=dict(os.environ, LOCALAPPDATA=str(folder / "local")))
        print("started", region, port, self.instance, self.proc.pid, flush=True)

    def heartbeat(self):
        try:
            state = json.loads((self.world / "status.json").read_bytes())
            if (state["instance"] == self.instance and state["processId"] == self.proc.pid
                    and state["assignedRegion"] == self.region and state["online"]
                    and state["checkpointReady"] and abs(time.time()-state["serverUtc"]) < 10):
                if not self.ready:
                    marker = f"NetDriver listening on port {self.port}"
                    self.ready = marker in self.log.read_text(errors="replace")
                if self.ready:
                    return state
        except (OSError, KeyError, ValueError):
            pass
        return None

    def stop(self):
        if self.proc.poll() is not None:
            return
        (self.world / "shutdown.request").write_text(self.instance)
        try:
            self.proc.wait(timeout=15)
        except subprocess.TimeoutExpired:
            self.proc.terminate()
            try:
                self.proc.wait(timeout=10)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait()


class Pool:
    def __init__(self, binary, adapter, root, world, first=17900, capacity=4, grace=60):
        if not (1 <= capacity <= 64 and 1024 <= first <= 65536-capacity and grace >= 0):
            raise ValueError("invalid pool limits")
        self.binary, self.adapter, self.root = binary, adapter, root
        root.mkdir(parents=True, exist_ok=True)
        self.lock = (root / "pool.lock").open("a")
        try:
            fcntl.flock(self.lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError:
            self.lock.close()
            raise
        self.world, self.grace = world, grace
        self.ports = range(first, first+capacity)
        self.workers, self.retry = {}, {}
        self.routes = root / "routes.json"
        publish(self.routes, {})

    def launch(self, region, port):
        key = hashlib.sha256(json.dumps([self.world, region]).encode()).hexdigest()
        return Worker(self.binary, self.adapter, self.root / key, region, port, self.options(region))

    def options(self, region):
        return ()

    def reconcile(self, demand, leases):
        # demand is an authoritative snapshot. Missing lease information never means idle.
        now = time.monotonic()
        routes = {}
        for name, worker in list(self.workers.items()):
            code = worker.proc.poll()
            if code is not None:
                print("exited", name, code, flush=True)
                del self.workers[name]
                if code or worker.retiring is None:
                    self.retry[name] = now + 3
                continue
            state = worker.heartbeat()
            if worker.retiring is not None:
                # Do not reuse the endpoint while the old process is saving.
                if (worker.world / "retire.request").exists() or now - worker.retiring < 10:
                    continue
                # The process vetoed retirement (late arrival or save failure).
                worker.retiring = worker.idle = None
            if state is None:
                worker.idle = None
                if not worker.ready and now-worker.started > 120:
                    worker.stop()
                continue
            if name in demand or state["connectedClients"] or leases.get(name, True):
                worker.idle = None
            else:
                if worker.idle is None:
                    worker.idle = now
                if now-worker.idle >= self.grace:
                    (worker.world / "retire.request").write_text(worker.instance)
                    worker.retiring = now
                continue
            if name in demand:
                routes[name] = dict(instance=worker.instance, port=worker.port, worldId=self.world)
        used = {w.port for w in self.workers.values()}
        for name in self.retry.keys() - demand:
            del self.retry[name]
        for name in sorted(demand - self.workers.keys()):
            if now < self.retry.get(name, 0):
                continue
            for port in self.ports:
                if port in used:
                    continue
                try:
                    self.workers[name] = self.launch(name, port)
                except OSError as exc:
                    print("worker unavailable", name, port, exc, flush=True)
                    continue
                used.add(port)
                self.retry.pop(name, None)
                break
        publish(self.routes, routes)
        return routes

    def close(self):
        publish(self.routes, {})
        for worker in self.workers.values():
            worker.stop()
        self.lock.close()


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *args):
        return None


class Universe:
    def __init__(self, adapter):
        config = json.loads((adapter / "services.json").read_bytes())["economy"]
        self.url = config["endpoint"].rstrip("/")
        if config["autoStartLocal"] or not re.fullmatch(r"http://127\.0\.0\.1:[0-9]{1,5}", self.url):
            raise ValueError("Requires an existing loopback universe")
        self.http = urllib.request.build_opener(urllib.request.ProxyHandler({}), NoRedirect())
        self.headers = {"Content-Type": "application/json",
                        "X-SSW-Authority": (adapter / "authority.key").read_text().strip(),
                        "X-SSW-Regional": (adapter / "regional.key").read_text().strip()}
        self.world = self.read("/v1/universe")["worldId"]

    def read(self, path, body=None):
        req = urllib.request.Request(self.url+path, None if body is None else json.dumps(body).encode(),
                                     self.headers)
        with self.http.open(req, timeout=5) as response:
            return json.load(response)

    def leased(self, region):
        view = self.read("/v1/commands", dict(action="fleet_view", region=region, worldId=self.world))
        if view["worldId"] != self.world:
            raise ValueError("world changed")
        return any(f["owner"] != "universe" for f in view["near"])


def tick(pool, universe):
    snapshot = json.loads((pool.root / "demand.json").read_bytes())
    names = snapshot["regions"]
    if (snapshot["worldId"] != pool.world or not isinstance(names, list) or len(names) > 256
            or any(not isinstance(n, str) or not re.fullmatch(r"[\w][\w .'-]{0,95}", n) for n in names)):
        raise ValueError("invalid demand")
    demand = set(names)
    # Check new assignments against the catalog and recheck leases before retiring.
    leases = {}
    if len(set(n.casefold() for n in demand)) != len(demand):
        raise ValueError("ambiguous region names")
    for name in sorted(demand | pool.workers.keys()):
        if name not in demand or name not in pool.workers:
            try:
                leases[name] = universe.leased(name)
            except (OSError, ValueError, KeyError, TypeError) as exc:
                print("region unavailable", name, exc, flush=True)
                demand.discard(name)
    return pool.reconcile(demand, leases)


if __name__ == "__main__":
    os.umask(0o077)
    parser = argparse.ArgumentParser()
    for key in ("binary", "adapter", "root"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--capacity", type=int, default=4)
    parser.add_argument("--grace", type=int, default=60)
    parser.add_argument("--first", type=int, default=17900)
    args = parser.parse_args()
    universe = Universe(args.adapter.resolve())
    pool = Pool(args.binary.resolve(), args.adapter.resolve(), args.root.resolve(), universe.world,
                args.first, args.capacity, args.grace)
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))
    try:
        while True:
            try:
                tick(pool, universe)
            except (OSError, ValueError, KeyError, TypeError) as exc:
                publish(pool.routes, {})
                print("routing paused", exc, flush=True)
            time.sleep(1)
    finally:
        pool.close()

"""Run two packaged NullRHI pilots through the QA launcher and private WSL stdio relay."""
from pathlib import Path
import heapq
import itertools
import json
import os
import queue
import random
import re
import socket
import statistics
import struct
import subprocess
import sys
import threading
import time

ROOT = Path(__file__).resolve().parents[2]
CLOCK = time.monotonic


def read_responses(pipe, inbox):
    while header := pipe.read(4):
        port, size = struct.unpack("!HH", header)
        inbox.put((port, pipe.read(size)))


def relay(sock, bridge, inbox, rng, sequence, backlog, stats, impaired, traffic=None, *, loss=.05, delay_range=(.080,.160)):
    def schedule(direction, port, data):
        if traffic is not None:
            traffic[direction]+=len(data)
            traffic["peakRelayQueue"]=max(traffic["peakRelayQueue"],len(backlog)+1)
        delay = 0
        if impaired:
            counters = stats.setdefault(f"{port}-{direction}", [0, 0])
            counters[0] += 1
            if rng.random() < loss:
                counters[1] += 1
                return
            delay = rng.uniform(*delay_range)
        heapq.heappush(backlog, (CLOCK()+delay, next(sequence), direction, port, data))

    for _ in range(256):
        try:
            data, (_, port) = sock.recvfrom(65535)
            schedule("up", port, data)
        except BlockingIOError:
            break
        except ConnectionResetError:
            continue
    while not inbox.empty():
        schedule("down", *inbox.get())
    while backlog and backlog[0][0] <= CLOCK():
        _, _, direction, port, data = heapq.heappop(backlog)
        if direction == "up":
            bridge.stdin.write(struct.pack("!HH", port, len(data))+data)
            bridge.stdin.flush()
        else:
            sock.sendto(data, ("127.0.0.1", port))


def rows(folder):
    log = folder / "client.log"
    if not log.exists():
        return [], []
    flights, peers = [], []
    for line in log.read_text(errors="replace").splitlines():
        if "[PairFlight]" in line and " pos=" in line:
            flights.append(dict(re.findall(r"(\w+)=([-\d.]+)", line.split("[PairFlight]")[1])))
        elif "[PairPeer]" in line and "speed=" in line:
            peers.append(dict(re.findall(r"(\w+)=([-\d.]+)", line.split("[PairPeer]")[1])))
    return flights, peers


def summarize(samples, other):
    flight, peers = samples
    ack = [int(r["ack"]) for r in flight]
    peer = {r["time"] for r in peers if r["hull"] == other}
    offsets = [float(r["offset"]) for r in flight]
    pending = [int(r["pending"]) for r in flight]
    if len({r["hull"] for r in flight}) != 1 or any(int(r["ack"])>int(r["sent"]) for r in flight):
        raise RuntimeError("Pilot changed hull or acknowledged an unsent input")
    return dict(hull=flight[0]["hull"], samples=len(ack), ackStart=ack[0], ackEnd=ack[-1],
                ackRegressions=sum(b<a for a,b in zip(ack,ack[1:])),
                peakSpeed=max(float(r["speed"]) for r in flight),
                predicted=sum(int(r["predicted"]) for r in flight),
                peakPending=max(pending), medianPending=statistics.median(pending),
                offsetP95=statistics.quantiles(offsets,n=100,method="inclusive")[94],
                offsetMax=max(offsets), movingPeerUpdates=len(peer))


def run(directory, launcher, stage):
    import psutil
    if not (stage/"StarshatterWars/Binaries/Win64/StarshatterWars.exe").is_file():
        raise FileNotFoundError("Expected packaged Development client")
    if not (directory.parent/"server.log").is_file():
        raise FileNotFoundError("Start pair_server.sh in the parent run folder first")
    directory.mkdir(parents=True, exist_ok=False)
    folders = [directory / str(i) for i in (1,2)]
    rng, sequence = random.Random(947), itertools.count()
    backlog, inbox, stats, children, report = [], queue.Queue(), {}, [], {}
    with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as sock:
        sock.bind(("127.0.0.1",17883))
        sock.setblocking(False)
        relay_args = ["wsl.exe","-d","Ubuntu","--exec"]
        namespace = os.environ.get("SSW_PAIR_NETNS")
        if namespace:
            if not namespace.isdecimal() or int(namespace)<2:
                raise ValueError("Expected the private pair server namespace PID")
            relay_args += ["nsenter","-t",namespace,"-U","-n","--preserve-credentials"]
        bridge = subprocess.Popen(relay_args+["python3","-I","loopback.py"],
                                  cwd=Path(__file__).parent,stdin=subprocess.PIPE,stdout=subprocess.PIPE)
        threading.Thread(target=read_responses,args=(bridge.stdout,inbox),daemon=True).start()
        try:
            for folder in folders:
                children.append(subprocess.Popen([launcher,"--verify-universe","pair",folder,stage],cwd=ROOT))
            for phase, duration in (("warmup",150),("clean",12),("impaired",35),("recovery",12)):
                start = CLOCK()
                check = start
                before = [list(map(len,rows(f))) for f in folders]
                print(phase,flush=True)
                while CLOCK()-start < duration:
                    relay(sock,bridge,inbox,rng,sequence,backlog,stats,phase=="impaired")
                    if CLOCK() >= check:
                        if bridge.poll() is not None or any(p.poll() is not None for p in children):
                            raise RuntimeError("relay or client exited")
                        check = CLOCK()+.5
                        if phase=="warmup" and all(len(rows(f)[0])>40 for f in folders):
                            break
                    time.sleep(.001)
                if phase=="warmup":
                    if not all(len(rows(f)[0])>40 for f in folders):
                        raise TimeoutError("two flights did not start")
                    continue
                samples = [[r[n:] for r,n in zip(rows(f),idx)] for f,idx in zip(folders,before)]
                report[phase] = [summarize(s,samples[1-i][0][0]["hull"]) for i,s in enumerate(samples)]
                report["packets_attempted_dropped"] = stats
                print(report[phase],flush=True)
                (directory/"report.json").write_text(json.dumps(report,indent=2))
            if not __debug__:
                raise RuntimeError("Do not disable flight checks with python -O")
            assert len(stats)==4 and all(d>0 for n,d in stats.values())
            assert len({p["hull"] for p in report["clean"]})==2
            for phase in ("clean","impaired","recovery"):
                for i,pilot in enumerate(report[phase]):
                    assert pilot["hull"]==report["clean"][i]["hull"]
                    assert pilot["ackEnd"]>pilot["ackStart"]+40 and not pilot["ackRegressions"]
                    assert pilot["movingPeerUpdates"]>10 and pilot["predicted"]>40
                    assert pilot["peakSpeed"]>1
            for clean, impaired, recovered in zip(report["clean"], report["impaired"], report["recovery"]):
                assert clean["ackEnd"] <= impaired["ackStart"] <= impaired["ackEnd"] <= recovered["ackStart"]
                assert impaired["medianPending"] > clean["medianPending"]
                assert recovered["medianPending"] <= clean["medianPending"] + 2
            for log in [directory.parent/"server.log"]+[f/"client.log" for f in folders]:
                errors=[line for line in log.read_text(errors="replace").splitlines()
                        if ": Error:" in line or "Fatal error:" in line]
                if errors:
                    raise RuntimeError(f"{len(errors)} runtime errors in {log}: {errors[0]}")
            print("PASS",flush=True)
        finally:
            for proc in children:
                if proc.poll() is None:
                    for child in psutil.Process(proc.pid).children():
                        if child.name().lower()=="starshatterwars.exe":
                            child.terminate()
            bridge.stdin.close()
            bridge.wait(timeout=15)
            for proc in children:
                proc.wait(timeout=30)


if __name__=="__main__":
    run(*(Path(arg).resolve() for arg in sys.argv[1:]))

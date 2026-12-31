"""Local spectator capacity test for a cooked FractalVerse server and the SG1 WSL package.
Usage: python Tools/FractalVerse/capacity.py <server archive directory> <Linux tar.gz> <UE fixture>
"""
import json
import os
from pathlib import Path
import subprocess
import sys
import time
import uuid

limit = 64
# Only start the full set of editor clients on an explicitly sized test host.
guests = int(os.getenv("SSW_TEST_GUESTS", "8"))
if not 2 <= guests <= limit:
    raise ValueError("SSW_TEST_GUESTS must be between 2 and 64")
root = Path(__file__).resolve().parents[2]
run = root / "Saved" / "FlightWSL" / ("capacity-" + time.strftime("%Y%m%d-%H%M%S"))
run.mkdir(parents=True)
print(run, flush=True)
exe = Path(sys.argv[1]).resolve() / "WindowsServer/StarshatterWars/Binaries/Win64/FractalVerse.exe"
editor = Path(os.getenv("SSW_ENGINE_ROOT", "C:/UE/UnrealEngine-5.8.4")) / "Engine/Binaries/Win64/UnrealEditor-Cmd.exe"
assert exe.is_file() and editor.is_file()
settings = run / "services.json"
settings.write_text(json.dumps(dict(schema=1, revision=1, economy=dict(endpoint="http://127.0.0.1:18981", autoStartLocal=False))))
world = run / "World"
instance = uuid.uuid4().hex
processes = {}
events = []


def log(name):
    path = run / (name + ".log")
    return path.read_text(errors="replace") if path.exists() else ""


def status():
    try:
        result = json.loads((world / "status.json").read_text(encoding="utf-8-sig"))
        if result["instance"] == instance and result["processId"] == processes["server"].pid:
            return result
    except (FileNotFoundError, json.JSONDecodeError):
        pass
    return {}


def wait_for(label, predicate, timeout=180):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        for key in ("server", "linux"):
            if key in processes and processes[key].poll() is not None:
                raise RuntimeError(f"{key} exited during {label}")
        if predicate():
            print(label, flush=True)
            events.append(dict(event=label, clients=status().get("connectedClients")))
            (run / "checks.json").write_text(json.dumps(events, indent=2))
            return
        time.sleep(1)
    raise TimeoutError(f"{label}, connected={status().get('connectedClients')}")


def start(name, args, cwd=root):
    with (run / (name + ".out")).open("wb") as output:
        processes[name] = subprocess.Popen([str(x) for x in args], cwd=cwd, stdout=output,
                                           stderr=subprocess.STDOUT, creationflags=subprocess.CREATE_NO_WINDOW)


def common(name):
    return ["-unattended", "-nosound", "-NullRHI", "-nop4", "-nosplash", "-DisablePython",
            "-SSWLogging", "-stdout", "-SSWServicesConfig=" + str(settings),
            "-SSWEconomyStateDir=" + str(run / "Adapter"), "-abslog=" + str(run / (name + ".log"))]


def client(name, options=(), protocol=2):
    start(name, [editor, root / "StarshatterWars.uproject", f"127.0.0.1:18983?FractalVerseProtocol={protocol}",
                 "-game", "-SSWFractalVerseClient", "-UserDir=" + str(run / name),
                 "-ExecCmds=t.MaxFPS 20", *common(name), *options])


def received(name):
    return log(name).count("[FractalVerseClient] Confirmed revision") >= 2


def stop(name):
    proc = processes[name]
    if proc.poll() is None:
        proc.terminate()
        proc.wait(timeout=30)


try:
    start("linux", ["wsl.exe", "-d", "Ubuntu", "--exec", "bash", "Tools/FractalVerse/flight_service.sh",
                    run.relative_to(root).as_posix(), *(Path(x).resolve().relative_to(root).as_posix() for x in sys.argv[2:4])])
    wait_for("Linux NPC world active", lambda: (run / "heartbeats.log").is_file())
    start("server", [exe, "/Game/Maps/Transition?game=/Script/StarshatterWars.FractalVerseGameMode",
                     "-server", "-SSWFractalVerseServer", "-MULTIHOME=127.0.0.1", "-port=18983",
                     "-FractalVerseInstance=" + instance, "-FractalVerseSaveDir=" + str(world),
                     "-FractalVerseTestSeconds=2400", *common("server")], exe.parent)
    wait_for("Dedicated server ready", lambda: status().get("checkpointReady") and status().get("maximumClients") == limit)
    client("p1", ["-FractalVerseProbeTransfer"])
    wait_for("Guest snapshots and denied transfer", lambda: received("p1") and "accepted=0" in log("p1"))
    client("incompatible", protocol=1)
    wait_for("Mismatched protocol refused", lambda: "protocol does not match" in log("server")+log("incompatible"))
    stop("incompatible")
    variants = {2: ["-PktIncomingLagMin=80", "-PktIncomingLagMax=160", "-PktIncomingLoss=5"],
                3: ["-PktOrder=1"], 4: ["-PktDup=5"], 5: ["-PktLoss=5"]}
    for number in range(2, guests + 1):
        name = f"p{number}"
        client(name, variants.get(number, []))
        wait_for(f"{number} simultaneous guests", lambda: status().get("connectedClients") == number and received(name), 300)
    (run / f"guests-{guests}.json").write_text(json.dumps(status(), indent=2))
    if guests == limit:
        offset = len(log("server"))
        client("overflow")
        def refused():
            # Only the new login refusal counts. An earlier protocol rejection and
            # unrelated strings such as "fullscreen" cannot satisfy this check.
            lines = (log("server")[offset:] + "\n" + log("overflow")).lower().splitlines()
            return any(("prelogin failure:" in line or "failure received" in line or "failure message" in line)
                       and ("full" in line or "gamefull" in line) for line in lines)
        wait_for("Guest 65 refused", refused)
        stop("overflow")
    assert status()["connectedClients"] == guests
    stop(f"p{guests}")
    wait_for("Abandoned slot released", lambda: status().get("connectedClients") == guests - 1)
    client("rejoin")
    wait_for(f"{guests} guests after reconnect", lambda: status().get("connectedClients") == guests and received("rejoin"))
    (run / "rejoined.json").write_text(json.dumps(status(), indent=2))
finally:
    for name in list(processes):
        if name not in ("server", "linux"):
            stop(name)
    if "server" in processes:
        (world / "shutdown.request").write_text(instance) if world.is_dir() else None
        try:
            processes["server"].wait(timeout=40)
        except subprocess.TimeoutExpired:
            stop("server")
    (run / "stop").touch()
    if "linux" in processes:
        processes["linux"].wait(timeout=60)
assert processes["linux"].returncode == processes["server"].returncode == 0
assert (world / "head").exists()

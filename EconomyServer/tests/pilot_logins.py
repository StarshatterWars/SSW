"""Two isolated, launcher-started Windows NullRHI clients -> WSL loopback. No EOS."""
from pathlib import Path
import subprocess as sp
import sys
import tempfile
import time


def server(exe, folder):
    import os,secrets
    from pilot_moderation import change
    os.environ["SSW_MODERATION_KEY"]=secrets.token_hex(32)
    from pilot_registry import Worker, Universe, running, pkg, pilot_mail
    with tempfile.TemporaryDirectory(prefix="SSWPilotFixture-") as path:
        root=Path(path)
        state=root/"service"
        state.mkdir()
        pkg.BINARY=pkg.ROOT/"Binaries/Linux/FractalVerse"
        binary=pkg.setup(root)
        with running(exe,pkg.DATA,state) as call:
            pkg.bootstrap(call,state)
            service=Universe(state)
            worker=Worker(binary,state,root/"server","Janek",17883,(
                "-SSWUniversePilots","-SSWPilotLoginFixture","-FractalVerseAllowNewPilot",
                "-FractalVerseTestSeconds=360"))
            try:
                deadline=time.monotonic()+340
                while worker.proc.poll() is None and time.monotonic()<deadline:
                    pilot_mail(worker,service)
                    if not (folder/"ready").exists() and worker.heartbeat() and worker.ready:
                        (folder/"ready").touch()
                    if not (folder/"denied").exists() and worker.log.exists() and b"[PilotLoginFixture] accepted=0" in worker.log.read_bytes():
                        (folder/"denied").touch()
                    if (folder/"ban").exists() and not (folder/"revoked").exists():
                        if not (folder/"issued").exists():
                            row,=call("/v1/ops/roster",regional=True)["Pilots"]
                            change(call,row[1],row[11] if (folder/"logout").exists() else True)
                            (folder/"issued").touch()
                        if "Login revoked or expired" in worker.log.read_text(errors="replace"):
                            (folder/"revoked").touch()
                    if (folder/"stop").exists():
                        (worker.world/"shutdown.request").write_text(worker.instance)
                    time.sleep(.08)
            finally:
                if worker.proc.poll() is None:
                    worker.stop()
                if worker.log.exists():
                    log=worker.log.read_bytes()
                    (folder/"server.log").write_bytes(log)
                    assert log.count(b"[PilotLoginFixture] accepted=1")==1
                    assert log.count(b"[PilotLoginFixture] accepted=0")==1


def windows(exe,launcher,stage):
    import psutil
    import queue
    import itertools
    import random
    import socket
    import threading
    sys.path.insert(0,str(Path.cwd()/"Tools/FractalVerse"))
    from pair_flight import relay,read_responses
    folder=Path(tempfile.mkdtemp(prefix="pilot-login-",dir="Saved")).resolve()
    if "--logout" in sys.argv:
        (folder/"logout").touch()
    print("Evidence",folder,flush=True)
    wsl=["wsl.exe","-d","Ubuntu","--exec","python3","-Bu"]
    host=sp.Popen([*wsl,"EconomyServer/tests/pilot_logins.py","--wsl",exe,"Saved/"+folder.name])
    clients=[]
    try:
        until=time.monotonic()+100
        while not (folder/"ready").exists():
            if host.poll() is not None or time.monotonic()>until:
                raise RuntimeError("WSL worker did not start")
            time.sleep(.3)
        with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as sock:
            sock.bind(("127.0.0.1",17883))
            sock.setblocking(False)
            bridge=sp.Popen([*wsl,"Tools/FractalVerse/loopback.py"],stdin=sp.PIPE,stdout=sp.PIPE)
            inbox=queue.Queue()
            threading.Thread(target=read_responses,args=(bridge.stdout,inbox),daemon=True).start()
            sequence=itertools.count()
            rng=random.Random(1)
            backlog=[]
            try:
                for idx in (1,2):
                    dest=folder/str(idx)
                    clients.append(sp.Popen([launcher,"--verify-universe","pair",dest,stage]))
                    target=dest/"client.log"
                    until=time.monotonic()+100
                    marker="[FractalVerseClient] Pilot binding confirmed=1" if idx==1 else "Server refused duplicate pilot"
                    # The fixture can reject synchronously before the connection receives its first RPC.
                    # Require the server denial plus two live status replies without pilot ownership.
                    while True:
                        relay(sock,bridge,inbox,rng,sequence,backlog,{},False)
                        if time.monotonic()>until or any(p.poll() is not None for p in clients):
                            raise RuntimeError(f"Client {idx} did not reach expected login result")
                        if idx==1 and target.exists() and marker in target.read_text(errors="replace"):
                            break
                        if idx==2 and (folder/"denied").exists() and target.exists() and target.read_bytes().count(b"[FractalVerseClient] Confirmed revision")>=2:
                            break
                        time.sleep(.006)
                    if idx==1:
                        baseline=target.read_bytes().count(b"Pilot binding confirmed=1")
                    else:
                        assert b"Pilot binding confirmed=1" not in target.read_bytes()
                        assert (folder/"1/client.log").read_bytes().count(b"Pilot binding confirmed=1")>baseline
                    print(marker,flush=True)
                (folder/"ban").touch()
                until=time.monotonic()+30
                while time.monotonic()<until:
                    relay(sock,bridge,inbox,rng,sequence,backlog,{},False)
                    client=(folder/"1/client.log").read_text(errors="replace")
                    if (folder/"revoked").exists() and ("ConnectionLost" in client or "NMT_Failure" in client or
                            "UNetConnection::Close" in client or "ReturnToMainMenu" in client):
                        print("PASS client disconnected", "forced logout" if (folder/"logout").exists() else "ban",flush=True)
                        break
                    time.sleep(.01)
                else:
                    raise AssertionError("Missing moderation disconnect")
            finally:
                for proc in clients:
                    if proc.poll() is None:
                        for game in psutil.Process(proc.pid).children():
                            if game.name().lower()=="starshatterwars.exe":
                                game.terminate()
                bridge.stdin.close()
                bridge.wait(timeout=12)
                for proc in clients:
                    proc.wait(timeout=20)
    finally:
        (folder/"stop").touch()
        host.wait(timeout=45)
    assert host.returncode==0
    print("PASS duplicate connection refused, first client still receiving pilot updates")


if __name__=="__main__":
    if sys.argv[1]=="--wsl":
        server(Path(sys.argv[2]),Path(sys.argv[3]))
    else:
        windows(sys.argv[1],Path(sys.argv[2]).resolve(),Path(sys.argv[3]).resolve())

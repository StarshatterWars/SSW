"""Two independent UE workers as pilot clients of the WSL loopback registry.
No player identity RPCs, external logins, real saves or rendering.
"""
from pathlib import Path
import hashlib
import json
import sys
import tempfile
import time
from pilot_registry import Worker, Universe, running, pkg, pilot_mail, route


class Seat:
    def __init__(self, root, binary, state, name, port, options=()):
        self.service=Universe(state)
        self.worker=Worker(binary,state,root/name,"Janek",port,(
            "-SSWUniversePilots","-SSWPilotRegistryFixture","-FractalVerseTestSeconds=240",*options))
        self.actions=[]

    def pump(self):
        w=self.worker
        if w.proc.poll() is not None:
            return
        for path in w.world.glob("pilot-*.request"):
            self.actions.append(json.loads(path.read_text(encoding="utf-8-sig")))
        pilot_mail(w,self.service)

    def marked(self, marker):
        p=self.worker.world/("pilot."+marker)
        return p.exists() and p.read_text(encoding="utf-8-sig")==self.worker.instance

    def view(self):
        return (self.worker.world/"pilot.view").read_text(encoding="utf-8-sig")

    def quit(self):
        (self.worker.world/"shutdown.request").write_text(self.worker.instance)


def check(exe):
    with tempfile.TemporaryDirectory(prefix="SSWPilotFixture-") as path:
        root=Path(path)
        state=root/"service"
        state.mkdir()
        pkg.BINARY=pkg.ROOT/"Binaries/Linux/FractalVerse"
        binary=pkg.setup(root)
        with running(exe,pkg.DATA,state) as call:
            world=pkg.bootstrap(call,state)
            clients=[]
            def start(*args):
                seat=Seat(root,binary,state,*args)
                clients.append(seat)
                return seat

            def wait(test, seconds=60):
                until=time.monotonic()+seconds
                while time.monotonic()<until:
                    for seat in clients:
                        seat.pump()
                    if test():
                        return
                    time.sleep(.08)
                for c in clients:
                    print(c.worker.port,c.worker.proc.poll(),[a["action"] for a in c.actions],
                        c.marked("pass"),c.marked("denied"),flush=True)
                    if c.worker.log.exists():
                        print(*[x[:200] for x in c.worker.log.read_text(errors="replace").splitlines()
                                if "Error:" in x or "PilotRegistry]" in x][-5:],sep="\n")
                raise AssertionError("Timed out waiting for pilot transfer")

            try:
                a=start("first",17971,("-FractalVerseImportLegacyPilots","-SSWPilotFixtureChange"))
                wait(lambda:a.marked("pass"))
                assert a.view()=="9007199254740993|Offline Pilot"
                source,=(a.worker.world/"LegacyImports").glob("*.sav")
                digest=hashlib.sha256(source.read_bytes()).digest()
                wait(lambda:sum(x["action"]=="sync" for x in a.actions)>=2)
                stale=dict([x for x in a.actions if x["action"]=="sync"][-1],worldId=world)
                call(route,stale,409,regional=True)
                print("PASS first client periodic save and stale revision rejection",flush=True)
                blocked=start("second",17972)
                wait(lambda:blocked.marked("denied"))
                assert not blocked.marked("pass")
                blocked.quit()
                wait(lambda:blocked.worker.proc.poll() is not None)
                assert a.worker.proc.poll() is None
                print("PASS second client denied while first remains connected",flush=True)
                a.quit()
                wait(lambda:a.worker.proc.poll() is not None)
                assert a.actions[-1]["action"]=="release"
                b=start("second",17972,("-SSWPilotFixtureChange",))
                wait(lambda:b.marked("pass"))
                assert b.view()=="9007199254740986|After transfer",b.view()
                assert not (b.worker.world/"LegacyImports").exists()
                assert b.actions[0]["action"]=="acquire"
                call(route,dict(stale,version=a.actions[-1]["version"]),409,regional=True)
                print("PASS clean handoff without any local save, old owner rejected",flush=True)
                wait(lambda:any(x["action"]=="sync" for x in b.actions))
                b.worker.proc.kill()
                b.worker.proc.wait(timeout=10)
                req=dict(a.actions[0],worldId=world,sessionId="9"*32)
                call(route,req,409,regional=True)
                print("PASS immediate takeover after worker crash refused, waiting for lease expiry",flush=True)
                time.sleep(26)
                again=start("first",17971)
                wait(lambda:again.marked("pass"))
                assert again.view()=="9007199254740979|After transfer",again.view()
                assert hashlib.sha256(source.read_bytes()).digest()==digest
                again.quit()
                wait(lambda:again.worker.proc.poll() is not None)
                print("PASS automatic retrieval over stale checkpoint after crash and lease timeout",flush=True)
            finally:
                for seat in clients:
                    proc=seat.worker.proc
                    if proc.poll() is None:
                        proc.kill()
                        proc.wait(timeout=10)


if __name__=="__main__":
    check(Path(sys.argv[1]).resolve())

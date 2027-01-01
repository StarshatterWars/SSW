"""WSL only. Disposable universe and dedicated-server checkpoints, no EOS or renderer."""
import hashlib
import json
from pathlib import Path
import sys
import tempfile
import time
import packaged_fleet as pkg
from timeline_audit import running

sys.path.insert(0,str(pkg.ROOT/"Tools/FractalVerse"))
from matchmaker import pilot_mail
from region_pool import Universe, Worker

route="/v1/universe/pilot"


def fixture(binary, state, root):
    service=Universe(state)
    worker=Worker(binary,state,root/"region","Janek",17968,(
        "-SSWUniversePilots","-SSWPilotRegistryFixture","-FractalVerseImportLegacyPilots",
        "-FractalVerseTestSeconds=90"))
    receipt=None
    try:
        until=time.monotonic()+70
        while time.monotonic()<until and worker.proc.poll() is None:
            for path in worker.world.glob("pilot-*.request"):
                body=json.loads(path.read_text(encoding="utf-8-sig"))
                if receipt is None or body["action"]=="migrate":
                    receipt=body
                pilot_mail(worker,service)
            marker=worker.world/"pilot.pass"
            if marker.exists() and marker.read_text(encoding="utf-8-sig")==worker.instance:
                assert receipt
                return receipt
            time.sleep(.1)
        print("worker request",receipt and receipt["action"])
        for path in (worker.log,worker.folder/"console.log"):
            if path.exists():
                print(*[s[:230] for s in path.read_text(errors="replace").splitlines()
                        if any(key in s for key in ("PilotRegistry","Error:","Fatal","ready:"))][-8:],sep="\n")
        raise AssertionError("Pilot registration fixture failed")
    finally:
        (worker.world/"shutdown.request").write_text(worker.instance)
        until=time.monotonic()+12
        while worker.proc.poll() is None and time.monotonic()<until:
            pilot_mail(worker,service)
            time.sleep(.1)
        if worker.proc.poll() is None:
            worker.stop()


def check(exe, with_worker):
    with tempfile.TemporaryDirectory(prefix="SSWPilotFixture-") as tmp:
        root=Path(tmp)
        state=root/"service"
        state.mkdir()
        if with_worker:
            pkg.BINARY=pkg.ROOT/"Binaries/Linux/FractalVerse"
            binary=pkg.setup(root)
        with running(exe,pkg.DATA,state) as call:
            world=pkg.bootstrap(call,state)
            req=dict(worldId=world,authorityId="b"*32,principal="EOS:"+"c"*32,action="register")
            call(route,req,403)
            call(route,req,403,session="campaign",regional=True)
            call(route,dict(req,principal="Steam:76561"),400,regional=True)
            call(route,dict(req,principal="EOS:DisplayName"),400,regional=True)
            call(route,dict(req,worldId="other"),400,regional=True)
            call(route,dict(req,banned=True),400,regional=True)
            call(route,dict(req,banned=False),400,regional=True)
            call(route,dict(req,credits="400000"),400,regional=True)
            assert call(route,req,regional=True)["created"]
            assert req["principal"] not in json.dumps(call("/v1/ops/roster",regional=True))
            assert req["principal"] not in json.dumps(call("/v1/universe/definitions",regional=True))
            assert not call(route,req,regional=True)["created"]
            call(route,dict(req,authorityId="d"*32),409,regional=True)
            lookup=dict(req,action="lookup")
            assert call(route,lookup,regional=True)["record"]["banned"] is False
            assert call(route,lookup,regional=True)["record"]["credits"]=="50000"
            assert not call(route,dict(lookup,principal="EOS:"+"d"*32),regional=True)["found"]
            first=dict(req,action="acquire",sessionId="1"*32)
            second=dict(first,sessionId="2"*32)
            call(route,first,regional=True)
            call(route,second,409,regional=True)
            call(route,dict(second,authorityId="a"*32),409,regional=True)
            print("PASS authority, world isolation, repeated PUID, starter credits and conflicting owner",flush=True)
            if with_worker:
                receipt=fixture(binary,state,root)
                assert receipt["action"]=="migrate"
                saved,=(root/"region/world/LegacyImports").glob("*.sav")
                original=hashlib.sha256(saved.read_bytes()).digest()
                backup,=(root/"region/world/PilotImports").rglob("*.sav")
                assert original==hashlib.sha256(backup.read_bytes()).digest()
                assert not list((root/"region/world").glob("pilot-*.request"))
                args=dict(lookup,authorityId=receipt["authorityId"],principal=receipt["principal"])
                record=call(route,args,regional=True)["record"]
                assert record["banned"] is False
                assert not set(record["career"]).intersection(("chatMacros","hudColor","mfdModes","traffic","economy"))
                rows=call("/v1/ops/roster",regional=True)["Pilots"]
                assert any(r[0]=="Offline Pilot" and r[2]=="Migrated" for r in rows)
                assert "EOS:" not in json.dumps(rows) and "9007199254740993" not in json.dumps(rows)
                assert record["credits"]=="9007199254740993" and "Offline Pilot" in json.dumps(record["career"])
                assert record["credits"] in json.dumps(record["legacyLedger"])
                assert args["principal"] not in json.dumps(call("/v1/snapshot"))
                bundle=receipt["bundle"]
                bundle["sourceDigest"]=bundle["sourceDigest"].lower()
                bundle["files"]={k:v.lower() for k,v in bundle["files"].items()}
                retry=dict(args,action="migrate",bundle=bundle)
                assert not call(route,retry,regional=True)["created"]
                assert not call(route,dict(args,action="lookup"),regional=True)["record"].get("starterGrant")
                bad=dict(bundle,profileSlot="../other")
                call(route,dict(retry,bundle=bad),400,regional=True)
                other="EOS:"+"f"*32
                alternate=dict(bundle,ledger=dict(bundle["ledger"],wallets={other:record["credits"]}))
                call(route,dict(retry,principal=other,bundle=alternate),409,regional=True)
                call(route,dict(retry,bundle=dict(bundle,credits="-1")),400,regional=True)
                call(route,dict(retry,bundle=dict(bundle,credits="50000")),400,regional=True)
                call(route,dict(args,action="register"),409,regional=True)
                print("PASS UE migration, exact balance, no overwrite, duplicate save rejected",flush=True)
        with running(exe,pkg.DATA,state) as call:
            call(route,second,409,regional=True)
            settings=json.loads((state/"services.json").read_bytes())
            settings["economy"]["endpoint"]=call.endpoint
            (state/"services.json").write_text(json.dumps(settings))
            assert call(route,lookup,regional=True)["record"]["banned"] is False
            assert call(route,lookup,regional=True)["record"]["credits"]=="50000"
            if with_worker:
                assert fixture(binary,state,root)["action"]=="acquire"
                assert call(route,args,regional=True)["record"]==record
                assert hashlib.sha256(saved.read_bytes()).digest()==original
            print("PASS restart and record equality",flush=True)


if __name__=="__main__":
    check(Path(sys.argv[1]).resolve(),"--service-only" not in sys.argv)

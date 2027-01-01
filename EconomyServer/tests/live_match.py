"""Offline launcher bridge -> broker -> Linux UE -> disposable universe."""
from pathlib import Path
import json
import os
import select
import shutil
import socket
import subprocess as sp
import sys
import tempfile
import uuid

import packaged_fleet as pkg
from timeline_audit import running


def main(service, out, crash=True):
    pkg.STAGE = Path(os.environ["SSW_REGION_STAGE"])
    pkg.BINARY = pkg.ROOT/"Binaries/Linux/FractalVerse"
    binary = pkg.setup(out)
    bridge = (pkg.ROOT/"Launcher/WslFlightLink.cs").read_text().split('"""')[1]
    with tempfile.TemporaryDirectory() as tmp:
        home = Path(tmp)
        root = home/".local/state/ssw/fractalverse/pool"
        state = home/"adapter"
        state.mkdir()
        with running(service,pkg.DATA,state) as call:
            world = pkg.bootstrap(call,state)
            def group():
                return pkg.get_group(call,world)[0]
            start = group()
            config = home/"regions.json"
            config.write_text(json.dumps(dict(worldId=world,regions={"Jarnell":[start["id"]]},
                                              grace=3,capacity=1,first=18730)))
            manager = pkg.ROOT/"Tools/FractalVerse/matchmaker.py"
            clients = []
            log = (out/"broker.log").open("wb")
            broker = sp.Popen([sys.executable,"-Bu",manager,binary,state,root,config],
                              stdout=log,stderr=sp.STDOUT)
            def join():
                p = sp.Popen([sys.executable,"-I","-c",bridge,"17880","Jarnell",world],
                             stdin=sp.PIPE,stdout=sp.PIPE,env=dict(os.environ,HOME=tmp))
                clients.append(p)
                assert select.select([p.stdout],[],[],190)[0] and p.stdout.read(2)==b"FV"
                size = int.from_bytes(p.stdout.read(4),"big")
                assert 0<size<=8388608
                envelope = json.loads(p.stdout.read(size))
                assert envelope["worldId"]==world and envelope["schema"]==1
                data = json.loads(envelope["payload"])
                assert data["worldId"]==world and set(data)=={"worldId","oob","agents","skills","production","ships","galaxy","shipFits","awards","components","weapons","mining","services","guilds","commerce"}
                for domain,name in (("ships","Ships/ships"),("galaxy","Galaxy/galaxy")):
                    rows=data[domain][name]
                    assert rows==json.loads((pkg.DATA/(name+".json")).read_bytes())
                    assert rows==json.loads((root/"catalog"/(name+".json")).read_bytes())
                print("Bridge delivered",size,"bytes including ship designs and galaxy")
                files = ('Cargo/cargo', 'Cargo/recipes', 'Production/facilities', 'Production/factories', 'Production/blueprints', 'Production/blueprint_services')
                assert data["production"]=={f:json.loads((pkg.DATA/(f+".json")).read_bytes()) for f in files}
                assert data["skills"]=={f.stem:json.loads(f.read_bytes()) for f in (pkg.DATA/"Skills").glob("*.json")}
                assert data["agents"]==json.loads((pkg.DATA/"Agents/agents.json").read_bytes())
                assert data["oob"]=={f.stem:json.loads(f.read_bytes()) for f in (pkg.DATA/"Campaigns/OOB").glob("*.json")}
                return p
            def routes():
                return json.loads((root/"routes.json").read_bytes())
            try:
                sock = root/"match.sock"
                pkg.wait_for(sock.exists,broker,10)
                for key,name in [(world,"unlisted"),("wrong","Jarnell")]:
                    with socket.socket(socket.AF_UNIX) as s:
                        s.settimeout(4)
                        s.connect(str(sock))
                        s.sendall(json.dumps(dict(worldId=key,region=name)).encode()+b"\n")
                        assert not s.recv(1)
                assert not routes()
                print("Rejected unknown region and wrong world")
                a = join()
                route = routes()["Jarnell"]
                b = join()
                assert routes()["Jarnell"]==route
                live = group()
                assert live["owner"]=="regional" and live["worker"]==route["instance"]
                assert live["hulls"].keys()==start["hulls"].keys()
                print("Two bridge reservations, four hulls",live["version"],route)
                a.stdin.close()
                a.wait(4)
                pkg.wait_for(lambda: group()["version"]>live["version"],broker,28)
                saved = group()
                assert saved["owner"]=="regional" and b.poll() is None
                status, = root.glob("*/world/status.json")
                info = json.loads(status.read_bytes())
                pid = info["processId"]
                assert info["instance"]==route["instance"]
                args = Path(f"/proc/{pid}/cmdline").read_bytes()
                assert route["instance"].encode() in args and bytes(root) in args
                startup = status.parent.parent.joinpath("server.log").read_text(errors="replace")
                current=json.loads((root/"catalog/definitions.json").read_bytes())
                assert f"Imported {len(current['agents'])} agents from "+str(root/"catalog/Agents/agents.json") in startup
                assert "[Skills] Loaded 155 skill books" in startup
                assert f"[OOBJson] Loaded {sum(map(len,current['oob'].values()))} groups" in startup
                assert "[Blueprints] Loaded 223 NPC blueprint offers" in startup
                assert "Loaded 307 cargo definitions" in startup
                assert "[ProductionCatalog] JSON-only facilities=54 recipes=258" in startup
                for f,rows in json.loads((root/"catalog/definitions.json").read_bytes())["production"].items():
                    assert json.loads((root/"catalog"/(f+".json")).read_bytes())==rows
                print("Managed catalogs loaded")
                if crash:
                    os.kill(pid,9)
                    b.wait(8)
                    assert not routes()
                    print("Killed worker after checkpoint",saved["version"],"waiting for lease expiry")
                    c = join()
                    recovered = group()
                    assert recovered["worker"]!=saved["worker"] and recovered["owner"]=="regional"
                    assert recovered["version"]>=saved["version"]+3
                    assert recovered["hulls"].keys()==saved["hulls"].keys()
                    call("/v1/commands",dict(action="return_fleet",id=str(uuid.uuid4()),worldId=world,
                        formationId=saved["id"],worker=saved["worker"],version=saved["version"],
                        region="Jarnell",positionM=saved["positionM"],hulls=saved["hulls"]),400,regional=True)
                    print("Recovered",recovered["worker"],recovered["version"])
                else:
                    c,recovered = b,saved
                replacement = json.loads(status.read_bytes())
                assert replacement["instance"]==recovered["worker"]
                c.stdin.close()
                c.wait(5)
                pkg.wait_for(lambda: group()["owner"]=="universe",broker,18)
                pkg.wait_for(lambda: not Path("/proc/"+str(replacement["processId"])).exists(),broker,20)
                assert not routes()
                final = group()
                print("Returned",final["version"])
            finally:
                for p in clients:
                    if p.poll() is None:
                        p.terminate()
                        p.wait(5)
                broker.terminate()
                broker.wait(40)
                log.close()
                for path in root.glob("*/*.log"):
                    shutil.copyfile(path,out/path.name)
        with running(service,pkg.DATA,state) as call:
            assert group()["hulls"]==final["hulls"] and group()["version"]==final["version"]
            print("PASS restart and ownership")


if __name__=="__main__":
    main(Path(sys.argv[1]).resolve(),Path(sys.argv[2]).resolve(),"--clean-return" not in sys.argv[3:])

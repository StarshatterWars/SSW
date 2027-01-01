"""Exercise the production binary in a disposable loopback world with the UE NPC fixture."""
from concurrent.futures import ThreadPoolExecutor
import json
import math
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request

exe, data, fixture = sys.argv[1:]
catalog = json.loads((Path(data)/"Galaxy/galaxy.json").read_text(encoding="utf-8-sig"))
route = "/v1/universe"
climates={(r["system"],r["body"]):r for r in json.loads((Path(data)/"Galaxy/planet_biomes.json").read_bytes())["bodies"]}


def call(path, key="", body=None, expected=200):
    req = urllib.request.Request(url+path, data=None if body is None else json.dumps(body).encode(),
                                 headers={"Content-Type":"application/json","X-SSW-Authority":key})
    try:
        with urllib.request.urlopen(req, timeout=10) as response:
            assert response.status == expected, path
            return json.load(response)
    except urllib.error.HTTPError as error:
        if error.code != expected:
            raise
        error.close()


def authored_bodies(node):
    yield node
    for key in ("planet", "moon"):
        for child in node.get(key, []):
            yield from authored_bodies(child)


def verify(frame):
    rows = frame["system"]["bodies"]
    for i, body in enumerate(rows):
        p = body["systemPositionM"]
        assert all(math.isfinite(x) for x in p)
        if body["parent"] < 0:
            assert p == [0,0,0]
            continue
        assert body["parent"] < i and body["periodSeconds"] > 0
        origin = rows[body["parent"]]["systemPositionM"]
        e, a = body["eccentricity"], body["axisM"]
        assert a*(1-e)-.01 <= math.dist(p,origin) <= a*(1+e)+.01
        # Independent solution by bisection, with a separate relative coordinate check.
        mean = math.tau*frame["stardateSeconds"]/body["periodSeconds"]
        if not body["retrograde"]:
            mean = -mean
        mean = math.fmod(mean,math.tau)
        lo, hi = -math.tau, math.tau
        for _ in range(60):
            mid = (lo+hi)/2
            if mid-e*math.sin(mid) < mean:
                lo = mid
            else:
                hi = mid
        y = a*math.sqrt(1-e*e)*math.sin(mid)
        inc = body["inclinationRad"]
        target = [origin[0]+a*(math.cos(mid)-e), origin[1]+y*math.cos(inc), origin[2]+y*math.sin(inc)]
        assert math.dist(p,target) < .05, (body["name"],p,target)


with tempfile.TemporaryDirectory() as temp:
    root = Path(temp)
    with socket.socket() as sock:
        sock.bind(("127.0.0.1",0))
        port = sock.getsockname()[1]
    url = f"http://127.0.0.1:{port}"
    for restart in (False, True):
        process = subprocess.Popen([exe,"--data",data,"--state",temp,"--port",str(port),"--await-bootstrap"])
        try:
            for _ in range(300):
                assert process.poll() is None, "startup failed"
                try:
                    status = call("/status")
                    break
                except OSError:
                    time.sleep(.05)
            else:
                raise RuntimeError("startup timeout")
            key = (root/"authority.key").read_text().strip()
            assert status["server"]=="FractalEconomy" and status["protocol"]==1
            assert status["serverUtc"] == status["universe"]["serverUtc"]
            call(route,expected=403)
            call(route+"/systems/Janus","invalid",expected=403)
            if not restart:
                call(route,key,expected=503)
                result = call("/v1/commands",key,{"action":"bootstrap_npc","format":"SSW-UE-NPC-1",
                    "sourceId":"actual-UE-test","handoffId":"cross-process-fixture",
                    "snapshot":json.loads(Path(fixture).read_text(encoding="utf-8-sig"))})
                assert result["ok"]
                world = call(route,key)
                assert world["baseUtc"]+world["elapsedSeconds"]==world["serverUtc"]+6374505600
                assert world["systemCount"]==len(catalog["systems"])==len(world["systems"])
                cached = call(route+"?catalogVersion="+world["catalogVersion"],key)
                assert "systems" not in cached and "farcasters" not in cached
                gates = world["farcasters"]
                assert gates == json.loads((Path(data)/"Galaxy/farcasters.json").read_text(encoding="utf-8-sig"))
                edges = {(g["region"],g["destination"]) for g in gates}
                assert len(edges)==len(gates) and all((b,a) in edges for a,b in edges)
                assert {("Janek","Alystra"),("Navara","Trellis")} <= edges
                call(route+"/systems/UnknownSystem",key,expected=404)
                systems = [s["name"] for s in catalog["systems"]]
                assert set(systems)=={s["name"] for s in world["systems"]}
                owners, exits, routes, guidance = {}, {}, {}, {}
                fields = json.loads((Path(data)/"Galaxy/asteroid_fields.json").read_text())
                authored = {r["name"]: r for r in catalog["regions"]}
                assert set(fields)=={k for k,v in authored.items() if v["asteroids"]}
                count = regions = 0
                for name in systems:
                    frame=call(route+"/systems/"+name,key)
                    assert frame["worldId"]==world["worldId"] and frame["system"]["name"]==name
                    verify(frame)
                    assert frame["system"]["farcasters"]==[g for g in gates if g["system"]==name]
                    routes[name] = set(frame["system"]["links"])
                    profile = next(s for s in catalog["systems"] if s["name"]==name)
                    originals = {b["name"]:b for star in profile["stellar"] for b in authored_bodies(star)}
                    for body in frame["system"]["bodies"]:
                        src = originals[body["name"]]
                        if body["parent"]<0:
                            assert "weather" not in body
                        else:
                            climate=climates[name,body["name"]]
                            assert frame["system"]["weatherVersion"].startswith("atmos1-")
                            assert body["atmosphere"]==climate["atmosphere"]
                            assert body["weather"]["surfaceEnabled"]==(body["atmosphere"]["type"] not in ("Airless","GasGiant"))
                            assert all(v==climate[k] for k,v in body["weather"].items() if k!="surfaceEnabled")
                        assert math.isclose(body["inclinationRad"],math.radians(src.get("inclination",0)))
                        assert body["tiltRad"] == src.get("tilt",0)
                        assert body["regions"], (name, body.get("name"), "missing orbital region")
                        for r in body["regions"]:
                            a = authored[r["name"]]
                            assert r["parent"]==body["name"]==a["parent"]
                            assert r["orbitM"]==a["orbit"] and r["inclinationRad"]==a["inclination"]
                            assert "inclinationDeg" not in r and "inclinationDeg" not in body
                            assert "tiltRad" in body and "tiltDeg" not in body
                            point = r["systemPositionM"]
                            delta = [v-u for v,u in zip(point,body["systemPositionM"])]
                            assert math.isclose(math.hypot(*delta), a["orbit"], abs_tol=.05)
                            inc = a["inclination"]
                            assert abs(delta[2]*math.cos(inc)-delta[1]*math.sin(inc)) < .05
                            if r["periodSeconds"] > 0:
                                phase = math.fmod(-math.tau*frame["stardateSeconds"]/r["periodSeconds"],math.tau)
                                assert abs(delta[0]-a["orbit"]*math.cos(phase)) < .05
                            assert r["asteroidCount"]==a["asteroids"] and r["asteroidType"]==a["asteroidType"]
                            assert r["effectiveAsteroidType"]==(a["asteroidType"] or profile.get("asteroidType",""))
                            assert r.get("asteroidField")==fields.get(r["name"])
                            owners[r["name"]] = name
                            guidance[r["name"]] = (r["hopsToSystemGate"],r["towardSystemGates"])
                            exits[r["name"]] = set(r["gateDestinations"])
                    count += len(frame["system"]["bodies"])
                    regions += sum(len(b["regions"]) for b in frame["system"]["bodies"])
                assert {(a,b) for a,b in edges if owners[a]!=owners[b]} == {(a,b) for a in exits for b in exits[a]}
                for name in systems:
                    assert routes[name] == {owners[d] for r in exits if owners[r] == name
                                            for d in exits[r] if owners[d] != name}
                assert world["gateCount"]==len(edges)
                index = [r["name"] for r in catalog["regions"]]
                assert len(index)==len(owners) and set(index)==set(owners), "Incomplete or duplicated orbital region index"
                assert ("Rhomin", "Korius") in edges and ("Korius", "Rhomin") in edges
                ground = json.loads((Path(data)/"Galaxy/terrain_regions.json").read_text(encoding="utf-8-sig"))["regions"]
                flat = {r["name"]: r for r in catalog["regions"]}
                sites = {(r["system"],r["name"]):r for r in ground}
                assert len(sites)==len(ground)
                for system in catalog["systems"]:
                    for star in system["stellar"]:
                        for planet in star.get("planet", []):
                            for body in [planet, *planet.get("moon", [])]:
                                for region in body["region"]:
                                    assert region["parent"] == body["name"], (system["name"], body["name"], region)
                                    assert flat[region["name"]]["parent"] == body["name"], region["name"]
                                for place in body.get("locations", []):
                                    if place["type"]=="Airbase":
                                        assert sites[system["name"],place["name"]]["parent"]==body["name"]
                mines = json.loads((Path(data)/"Cargo/background_mining.json").read_text(encoding="utf-8-sig"))
                for mine in mines:
                    if not mine.get("SurfaceRegion"):
                        continue
                    site=sites[mine["System"],mine["SurfaceRegion"]]
                    assert site["mining"]["transferStation"]==mine["Region"]
                    assert owners[mine["PlanetWarehouse"].removesuffix(" Orbital Warehouse")]==mine["System"]
                graph={r:set() for r in owners}
                for a,b in edges:
                    graph[a].add(b)
                for origin in graph:
                    assert graph[origin], origin
                    seen, pending = set(), [origin]
                    while pending:
                        here = pending.pop()
                        if here not in seen:
                            seen.add(here)
                            pending.extend(graph[here]-seen)
                    assert seen==set(owners), (origin,set(owners)-seen)
                for origin,(distance,steps) in guidance.items():
                    local = {r for r in graph[origin] if owners[r]==owners[origin]}
                    if any(owners[r]!=owners[origin] for r in exits[origin]):
                        assert distance==0 and not steps
                    else:
                        assert distance==1+min(guidance[r][0] for r in local)
                        assert steps and set(steps)=={r for r in local if guidance[r][0]==distance-1}
                print(len(guidance), "regions reach original gateways locally, maximum hops",max(d for d,_ in guidance.values()))
                print(len(edges)//2, "paired gates,", len(graph)*(len(graph)-1), "reachable ordered region pairs")
                assert "Trellis" in exits["Navara"] and "Trellis" not in exits["Janek"]
                assert "Nero" in exits["Lornas"] and "Lornas" in exits["Nero"]
                assert "Trellis" in exits["Khaital"] and "Khaital" in exits["Trellis"]
                assert all(origin in exits[d] for origin in exits for d in exits[origin])
                assert "Kolchev" not in routes["Kolchev"] and "Korius" in routes["Kolchev"]
                print(sum(map(len,routes.values())), "directed system routes verified")
                print(len(systems),"systems",count,"bodies",regions,"regions")
                with ThreadPoolExecutor(8) as pool:
                    frames=list(pool.map(lambda i:call(route+"/systems/"+systems[i%len(systems)],key),range(64)))
                assert all(f["worldId"]==world["worldId"] and f["catalogVersion"]==world["catalogVersion"] for f in frames)
                field = fields["Jarnell Outer Belt"]["id"]
                claim = {"action":"extract_asteroid","id":"test-rock-1","worldId":world["worldId"],
                         "catalogVersion":world["catalogVersion"],"asteroidDay":world["asteroidDay"],
                         "fieldId":field,"rock":0,"expectedRemaining":1.0,"fraction":.75}
                path = "/v1/commands"
                reply = call(path,key,claim)
                assert reply["remaining"]==.25 and call(path,key,claim)==reply
                for invalid in ({"rock":-1},{"rock":99999},{"fieldId":"unknown"},
                                {"asteroidDay":world["asteroidDay"]-1},{"fraction":-.5},
                                {"catalogVersion":"old"},{"fraction":.25},{"expectedRemaining":.25,"fraction":.5}):
                    call(path,key,dict(claim,id="rejected",**invalid),expected=400)
                def read_belt():
                    return call(route+"/systems/Jarnell",key)["beltRemaining"]
                assert read_belt()=={field:{"0":.25}}
                assert field not in call(route+"/systems/Janus",key)["beltRemaining"]
                last = dict(claim,id="test-rock-2",expectedRemaining=.25,fraction=.25)
                assert call(path,key,last)["remaining"]==0
                assert read_belt()=={field:{"0":0}}
                first=call(route+"/systems/Janus",key)
                time.sleep(1.2)
            else:
                current=call(route+"/systems/Janus",key)
                verify(current)
                previous = {r["name"]:r for b in first["system"]["bodies"] for r in b["regions"]}
                for b in current["system"]["bodies"]:
                    for r in b["regions"]:
                        old = previous[r["name"]]
                        assert old["inclinationRad"] == r["inclinationRad"]
                        if r["orbitM"] > 0:
                            assert old["systemPositionM"] != r["systemPositionM"]
                assert current["worldId"]==first["worldId"] and current["catalogVersion"]==first["catalogVersion"]
                assert current["elapsedSeconds"]>first["elapsedSeconds"]
                assert current["system"]["bodies"][1]["systemPositionM"]!=first["system"]["bodies"][1]["systemPositionM"]
                verify(current)
                assert read_belt()=={field:{"0":0}} and call(path,key,last)["remaining"]==0
                again = {r["name"]:r["asteroidField"] for name in systems
                         for b in call(route+"/systems/"+name,key)["system"]["bodies"]
                         for r in b["regions"] if "asteroidField" in r}
                assert again==fields
                print(len(fields),"stable asteroid fields,",sum(len(f["rocks"]) for f in again.values()),"rocks")
            call("/shutdown",key,{})
            assert process.wait(timeout=25)==0
        finally:
            if process.poll() is None:
                process.terminate()
                process.wait(timeout=25)
print("Universe readiness, authentication, catalog, orbits, 64 reads and restart passed")

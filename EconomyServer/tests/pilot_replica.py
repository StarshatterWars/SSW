"""Check server-side recovery with disposable records, never installed saves."""
from pathlib import Path
import json
import sys
import tempfile
from pilot_registry import pkg, route, running

def check(exe):
    with tempfile.TemporaryDirectory() as tmp:
        state=Path(tmp)
        with running(exe,pkg.DATA,state) as call:
            world=pkg.bootstrap(call,state)
            defs=call("/v1/universe/definitions",regional=True)
            assert defs["worldId"]==world
            for group,names in {'ships': ['Ships/ships'], 'galaxy': ['Galaxy/galaxy'], 'shipFits': ['Ships/default_fits'], 'awards': ['Awards/awards', 'Awards/marakan'], 'components': ['Systems/sys'], 'weapons': ['Weapons/wep', 'Ships/missile_stores'], 'mining': ['Cargo/mining_crystals', 'Cargo/mining_drones', 'Cargo/mining_fittings'], 'services': ['Production/fleet_repairs', 'Production/station_services'], 'guilds': ['Guilds/guilds'], 'commerce': ['Cargo/credit_pricing', 'Ships/store_clothing', 'Ships/store_equipment']}.items():
                for key in names:
                    assert defs[group][key]==json.loads((pkg.DATA/(key+".json")).read_bytes())
            print("PASS faction ranks, medals, awards and component catalog parity")
            pilot=dict(principal="EOS:"+"a"*32,authorityId="b"*32,worldId=world)
            call(route,dict(pilot,action="register"),regional=True)
            session=dict(pilot,sessionId="c"*32)
            version=call(route,dict(session,action="acquire"),regional=True)["version"]
            for op,payload in (("sync","R1ZBUwAA"*4),("release","R1ZBUwAA"*6)):
                version=call(route,dict(session,action=op,version=version,payload=payload),regional=True)["version"]
        directory=state/"pilots"
        original={path:path.read_bytes() for path in directory.iterdir() if path.suffix in {".json",".current"}}
        assert len(original)==2 and len(list(directory.glob("*.verified")))==2
        for path in original:
            if path.suffix==".json": path.unlink()
            else: path.write_bytes(b'{"partial"')
        with running(exe,pkg.DATA,state) as call:
            assert all(p.read_bytes()==value for p,value in original.items())
            resumed=call(route,dict(session,action="acquire",sessionId="d"*32),regional=True)
            assert resumed["version"]==version and resumed["payload"]==payload
            assert len(list(directory.glob("*.verified")))==2
            print("PASS missing registration and truncated checkpoint recovered at latest revision")
if __name__=="__main__":
    check(Path(sys.argv[1]))

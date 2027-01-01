"""Exercise dispatch, locality and worker receipts in a disposable universe."""
import json
from pathlib import Path
import sys
import tempfile
from pilot_registry import pkg, route, running


def check(exe):
    stations = {g["Name"]: g for file in (pkg.DATA/"Campaigns/OOB").glob("*.json")
                for g in json.loads(file.read_bytes()) if g.get("Name", "").endswith(" Police and Customs")}
    assert len(stations) == 12
    expected = {"Police": {"Patrol", "Intercept", "Bounty"}, "Customs": {"Escort", "SignalTrace", "Salvage"}}
    with tempfile.TemporaryDirectory() as tmp:
        state = Path(tmp)
        with running(exe, pkg.DATA, state) as call:
            world = pkg.bootstrap(call, state)
            regions = {row[0]: row[1] for row in call("/v1/ops/roster", regional=True)["Regions"]}
            pilot = dict(principal="EOS:"+"d"*32, authorityId="b"*32, worldId=world)
            call(route, dict(pilot, action="register"), regional=True)
            session = dict(pilot, sessionId="c"*32)
            version = call(route, dict(session, action="acquire"), regional=True)["version"]

            def sync(op, **kw):
                nonlocal version
                result = call(route, dict(session, action="sync", version=version,
                              payload="R1ZBUwAA"*4, mission=dict(op=op, **kw)), regional=True)
                version = result["version"]
                return result["mission"]

            for station, group in stations.items():
                region = group["Region"]
                for role, kinds in expected.items():
                    agent = region + role + "Dispatch"
                    ctx = dict(system=regions[region], region=region, rank=2, empire=group["EmpireId"],
                               graduate=True, design="Falcon", hull="F1", serviceable=True, completed=[])
                    for invalid in [dict(region="Janek"), dict(empire="Pirate"), dict(graduate=False)]:
                        assert not sync("offer", agent=agent, context=dict(ctx, **invalid))["accepted"]
                    seen = set()
                    for design in (["Falcon"]*3 if role == "Police" else ["Falcon","Falcon","Zodiac"]):
                        ctx.update(design=design, hull=design+"-1")
                        result = sync("offer", agent=agent, context=ctx)
                        assert result["accepted"], (agent, design, result)
                        job = result["offer"]
                        assert job["station"] == station and job["title"] and job["rule"].startswith(role)
                        assert (job["kind"] == "Salvage") == (design == "Zodiac")
                        seen.add(job["kind"])
                        key = job["id"]
                        assert sync("accept", agent=agent, context=ctx, id=key)["accepted"]
                        assert sync("progress", id=key, hull=ctx["hull"], step=1, objectives={"arrived":True})["accepted"]
                        receipt = sync("complete", id=key, hull=ctx["hull"], step=2,
                                       deliveredPermille=1000, recovered=True)["receipt"]
                        assert receipt["award"] >= job["credits"] > 0
                        assert sync("complete", id=key)["receipt"] == receipt
                    assert seen == kinds, (agent, seen)
                    assert not sync("offer", agent=agent, context=ctx)["accepted"]
    print("PASS 12 stations, 24 dispatchers, 72 contracts, eligibility, cooldowns and replay-safe receipts")


if __name__ == "__main__":
    check(Path(sys.argv[1]).resolve())

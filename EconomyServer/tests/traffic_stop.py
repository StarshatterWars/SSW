"""Authenticated worker samples against a disposable universe, no display required."""
from pathlib import Path
import json
import sys
import tempfile
from pilot_registry import pkg, route, running


def check(exe, outcome):
    with tempfile.TemporaryDirectory() as tmp:
        state = Path(tmp)
        with running(exe, pkg.DATA, state) as call:
            pilot = dict(principal="EOS:"+"a"*32, authorityId="b"*32, worldId=pkg.bootstrap(call, state))
            call(route, dict(pilot, action="register"), regional=True)
            session = dict(pilot, sessionId="c"*32)
            version = call(route, dict(session, action="acquire"), regional=True)["version"]

            def sync(op, **kw):
                nonlocal version
                r = call(route, dict(session, action="sync", version=version, payload="R1ZBUwAA"*4,
                                     mission=dict(op=op, **kw)), regional=True)
                version = r["version"]
                return r

            ctx = dict(system="Janus", region="Navara", rank=2, empire="Terellian", graduate=True,
                       design="ZodiacPolice", hull="P1", serviceable=True, completed=[])
            agent = "NavaraCustomsDispatch"
            for _ in range(4):
                offer = sync("offer", agent=agent, context=ctx)["mission"]["offer"]
                key = offer["id"]
                if offer["kind"] == "TrafficStop":
                    break
                assert sync("accept", agent=agent, id=key, context=ctx)["mission"]["accepted"]
                sync("abandon", id=key)
            assert offer["kind"] == "TrafficStop"
            for design in ("Zodiac", "Falcon"):
                assert not sync("accept", agent=agent, id=key, context=dict(ctx, design=design))["mission"]["accepted"]
            assert sync("accept", agent=agent, id=key, context=ctx)["mission"]["accepted"]
            step = 0

            def sample(slot, metres=300, powered=True, harmed=False):
                nonlocal step
                step += 1
                return sync("progress", id=key, hull="P1", step=step, objectives=dict(
                    slot=slot, metres=metres, seconds=1, powered=powered, harmed=harmed))

            def finish(recovered=True):
                return sync("complete", id=key, hull="P1", step=step+1, recovered=recovered, deliveredPermille=1000)

            assert not finish()["mission"]["accepted"]
            seed = offer["seed"]
            runner = ((seed ^ (seed >> 16)) * 2654435761 & 0xffffffff) % 3
            clean = (runner+1) % 3
            for _ in range(3):
                r = sample(clean)
            assert r["activeMission"]["inspection"]["clearMask"] == 1 << clean
            sample(runner)
            sample(runner, powered=False)
            sample(runner)
            sample(runner, 1501)
            for _ in range(2):
                assert sample(runner)["activeMission"]["inspection"]["phase"] == 0
            assert sample(runner)["activeMission"]["inspection"]["phase"] == 1
            call(route, dict(session, action="release", version=version, payload="R1ZBUwAA"*4), regional=True)
            previous = session.copy()
            session.update(authorityId="f"*32, sessionId="e"*32)
            resume = call(route, dict(session, action="acquire"), regional=True)
            version = resume["version"]
            assert resume["enforcement"] == 0
            call(route, dict(previous, action="acquire"), expected=409, regional=True)
            assert resume["activeMission"]["inspection"]["phase"] == 1
            assert resume["activeMission"]["inspection"]["clearMask"] == 1 << clean
            if outcome == "harm":
                result = sample(clean, harmed=True)
            elif outcome == "escape":
                for _ in range(90):
                    result = sample(runner, 501)
            else:
                for _ in range(3):
                    sample(runner)
                sample(clean)
                for _ in range(4):
                    result = sample(runner)
                assert result["activeMission"]["inspection"]["phase"] == 2
                assert not finish(False)["mission"]["accepted"]
                result = finish()
            receipt = result["mission"]["receipt"]
            assert result["enforcement"] == {"harm":-5, "escape":-1, "success":2}[outcome]
            assert ("award" in receipt) == (outcome == "success")
            assert "activeMission" not in result
            assert finish()["enforcement"] == result["enforcement"]
            assert sync("status")["enforcement"] == result["enforcement"]
            call(route, dict(session, action="release", version=version, payload="R1ZBUwAA"*4), regional=True)
        with running(exe, pkg.DATA, state) as call:
            session = dict(previous, sessionId="1"*32)
            restored = call(route, dict(session, action="acquire"), regional=True)
            version = restored["version"]
            assert restored["enforcement"] == result["enforcement"]
            assert "activeMission" not in restored
            replay = finish()
            assert replay["mission"]["receipt"] == receipt
            assert replay["enforcement"] == restored["enforcement"]
            assert replay.get("unpaid", {}) == result.get("unpaid", {})
            print("PASS", outcome, receipt["outcome"], restored["enforcement"],
                  "worker transfer, writer exclusion, service restart and reward replay")


if __name__ == "__main__":
    ships = {row["Row"]: row for row in json.loads((pkg.DATA/"Ships/ships.json").read_bytes())}
    assert ships["ZodiacPolice"]["Model"] == ships["Zodiac"]["Model"]
    assert ships["ZodiacPolice"]["Sensor"] == ships["Zodiac"]["Sensor"]
    goods = {row["Name"]: row for row in json.loads((pkg.DATA/"Cargo/cargo.json").read_bytes())}
    assert goods["cipher relays"]["bIllicit"]
    assert all(not goods[k].get("bIllicit") for k in ("avionics", "carbon composite"))
    for scenario in ("success", "harm", "escape"):
        check(Path(sys.argv[1]).resolve(), scenario)

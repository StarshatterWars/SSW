"""Disposable local universe. No external login, live saves or renderer."""
from pathlib import Path
import json
import sys
import tempfile
from pilot_registry import pkg, route, running


def check(exe):
    with tempfile.TemporaryDirectory() as tmp:
        state = Path(tmp)
        with running(exe, pkg.DATA, state) as call:
            world = pkg.bootstrap(call, state)
            pilot = dict(principal="EOS:"+"d"*32, authorityId="b"*32, worldId=world)
            call(route, dict(pilot, action="register"), regional=True)
            key = "pilot-"+call("/v1/ops/roster", regional=True)["Pilots"][0][1]
            session = dict(pilot, sessionId="c"*32)
            version = call(route, dict(session, action="acquire"), regional=True)["version"]
            context = dict(system="Janus", region="Janek", rank=2, empire="Terellian",
                           graduate=True, design="Falcon", hull="F1", serviceable=True, completed=[])
            local = dict(context=context, agent="JanekTraffic")
            payload = "R1ZBUwAA"*4

            def sync(op, **kw):
                nonlocal version
                request = dict(session, action="sync", version=version, payload=payload,
                               mission=dict(op=op, **kw))
                result = call(route, request, regional=True)
                version = result["version"]
                return result

            assert not sync("offer", agent="JanekTraffic", context=dict(context, graduate=False))["mission"]["accepted"]
            offer = sync("offer", **local)["mission"]
            assert offer["accepted"], offer
            assert set(offer["offer"]["reward"])=={"TimeBonusSeconds","TimeBonusCredits","RecoveryBonusCredits"}
            job = offer["offer"]["id"]
            assert sync("accept", id=job, **local)["mission"]["accepted"]
            assert not sync("accept", id="wrong", **local)["mission"]["accepted"]
            campaign = "/v2/campaigns/"
            run = call(campaign+"create", dict(campaignId="3", pilotId=key, mode="coop",
                       public=False), graduate=key)["worldId"]
            host = call(campaign+"join", dict(worldId=run, pilotId=key), graduate=key)["session"]
            sortie = dict(worldId=run, missionId="Second Watch", attemptId="a", expectedStep=0, aircraft=["F1"],ready=[])
            call(campaign+"sortie", sortie, 409, session=host)
            assert sync("progress", id=job, step=1, objectives={"arrived":True}, hull="F1")["mission"]["accepted"]
            call(route, dict(session, action="release", version=version, payload=payload), regional=True)
        with running(exe, pkg.DATA, state) as call:
            session.update(authorityId="e"*32, sessionId="f"*32)
            lease = call(route, dict(session, action="acquire"), regional=True)
            version = lease["version"]
            assert lease["activeMission"]["step"] == 1
            final = sync("complete", id=job, hull="F1", step=2, deliveredPermille=1000, recovered=True)
            assert final["unpaid"][job] > 0
            assert sync("complete", id=job)["unpaid"] == final["unpaid"]
            host = call(campaign+"join", dict(worldId=run, pilotId=key), graduate=key)["session"]
            flight=call(campaign+"sortie", sortie, session=host)["campaign"]["sortie"]
            assert flight["reward"]==json.loads((pkg.DATA/"Agents/mission_rewards.json").read_bytes())["Default"]
            other = sync("offer", **local)["mission"]["offer"]["id"]
            assert not sync("accept", id=other, **local)["mission"]["accepted"]
            print("PASS Freeverse and campaign exclusion both ways, worker change, reload, receipt replay")


if __name__ == "__main__":
    check(Path(sys.argv[1]))

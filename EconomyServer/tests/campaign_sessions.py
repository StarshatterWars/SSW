"""One loopback service, independent pilot sessions and disposable saves only."""
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import sys
import tempfile
import threading
import time

from timeline_audit import running

ROUTE = "/v2/campaigns/"


def run(exe, data, fixture, state):
    field = json.loads((data/"Galaxy/asteroid_fields.json").read_bytes())["Jarnell Outer Belt"]["id"]
    pilot = "Nugget"
    wing = "Sparrow"

    def join(world, who, status=200):
        return call(ROUTE+"join", dict(worldId=world, pilotId=who), status, graduate=who).get("session")

    def action(world, key, op="state", status=200, **extra):
        return call(ROUTE+op, dict(worldId=world, **extra), status, session=key)

    with running(exe, data, state) as call:
        call("/v1/commands", dict(action="bootstrap_npc", format="SSW-UE-NPC-1",
                                  sourceId="audit", handoffId="fixture",
                                  snapshot=json.loads(fixture.read_bytes())))
        free = call("/v1/universe")
        seed = dict(campaignId="Solus", mode="coop", pilotId=pilot)
        call(ROUTE+"create", seed, 403, authority=False)
        call(ROUTE+"create", dict(seed, mode="arena"), 400, graduate=pilot)
        call(ROUTE+"create", dict(seed, startsAtUtc=-1), 400, graduate=pilot)
        start = int(time.time()) + 4
        scheduled = call(ROUTE+"create", dict(seed, public=True, startsAtUtc=start), graduate=pilot)["worldId"]
        def listing():
            return next(row for row in call(ROUTE+"browse", {"pilotId":wing})["campaigns"] if row["worldId"]==scheduled)
        def news():
            return call(ROUTE+"news",{"pilotId":"cadet"})["bulletins"]
        assert listing()["scheduled"] and not news()
        join(scheduled, pilot, 409)
        checkpoint = state/"campaigns"/scheduled/"economy.json"
        initial = json.loads(checkpoint.read_bytes())["payload"]["clock"]
        time.sleep(max(0, start-time.time()) + 1.1)
        assert not listing()["scheduled"] and listing()["online"] == 0
        assert news()==[{"campaignId":"Solus","startsAtUtc":start}]
        visitor = join(scheduled, wing)
        assert action(scheduled, visitor)["economySeconds"] < initial + .9
        action(scheduled, visitor, "leave")
        print("Scheduled opening, early join refusal and empty-world pause passed.")
        a, b, solo = [call(ROUTE+"create", dict(seed, mode=m), graduate=pilot)["worldId"] for m in ("coop","coop","solo")]
        assert news()==[{"campaignId":"Solus","startsAtUtc":start}]
        assert len({free["worldId"], a, b, solo}) == 4
        join("../freeverse", pilot, 400)
        join(free["worldId"], pilot, 403)
        join(a, wing, 403)
        owner, other, single = [join(w, pilot) for w in (a,b,solo)]
        action(solo, single, "grant", 403, memberId=wing)
        action(a, owner, "grant", memberId=wing)
        member = join(a, wing)
        join(b, wing, 403)
        action(a, member, "grant", 403, memberId="third")
        action(b, member, status=403)
        action(b, owner, status=403)
        action(a, None, status=403)
        call("/v1/snapshot", expected=403, session=member)
        call("/v1/commands", dict(action="npc_projection",worldId=a), 400)
        call("/v1/commands", {}, 403, session=owner)
        call(ROUTE+"state", {"worldId":a}, 403, session=member, authority=False)
        assert action(a, member)["online"] == 2
        print("Distinct Freeverse, solo and two co-op runs. Authority, scope and membership gates passed.")

        def fleet(w, token=None):
            path=ROUTE+"regional" if token else "/v1/commands"
            response=call(path,dict(action="fleet_view",worldId=w,region="Jarnell"),
                          session=token,regional=True)
            assert response["worldId"]==w
            return next(f for f in response["near"] if f["name"]=="Orison")
        start=fleet(a,owner)
        assert start==fleet(b,other)==fleet(solo,single)==fleet(free["worldId"])
        offer=dict(worldId=a,action="handoff",formationId=start["id"],region="Jarnell",
                   worker="test-worker",id="transfer",version=start["version"])
        call(ROUTE+"regional",offer,403,session=owner)
        call(ROUTE+"regional",offer,403,session=other,regional=True)
        result=call(ROUTE+"regional",offer,session=owner,regional=True)
        assert result["formation"]["owner"]=="pending"
        assert fleet(a,member)==result["formation"]
        assert start==fleet(b,other)==fleet(solo,single)==fleet(free["worldId"])
        print("Campaign lease shared by members only, other campaigns and Freeverse unchanged")

        # Launch requests at the same instant against the same server and rock.
        gate = threading.Barrier(2)
        def mine(w, session, amount):
            frame = action(w,session)
            args = dict(id="mine-1", catalogVersion=frame["catalogVersion"],
                        asteroidDay=frame["asteroidDay"], fieldId=field, rock=0,
                        expectedRemaining=1., fraction=amount)
            gate.wait(timeout=10)
            first = action(w,session,"extract",**args)
            assert first == action(w,session,"extract",**args)
            assert first["remaining"] == 1-amount
        with ThreadPoolExecutor(2) as pool:
            jobs = [pool.submit(mine,a,member,.25),pool.submit(mine,b,other,.75)]
            for job in jobs:
                job.result()

        def belt(w, key):
            return action(w,key,system="Jarnell")["beltRemaining"]
        assert belt(a,owner) == belt(a,member) == {field: {"0":.75}}
        assert belt(b,other) == {field: {"0":.25}}
        assert not belt(solo,single)
        assert not call("/v1/universe/systems/Jarnell")["beltRemaining"]
        print("Simultaneous mining passed. Wingman and leader share 75%, other party 25%, solo and Freeverse full.")

        result = dict(missionId="Broken Circuit",attemptId="sortie-1",expectedStep=0)
        action(a,member,"complete",403,**result)
        action(b,owner,"complete",403,**result)
        with ThreadPoolExecutor(2) as pool:
            replies = list(pool.map(lambda _: action(a,owner,"complete",**result),range(2)))
        assert replies[0]==replies[1]
        assert len(action(a,member)["campaign"]["missions"])==1
        assert not action(b,other)["campaign"]["missions"]
        assert not action(solo,single)["campaign"]["missions"]
        action(a,owner,"complete",409,**dict(result, attemptId="stale"))
        action(a,owner,"complete",409,**dict(result, missionId="changed"))
        action(a,owner,"leave")
        action(a,owner,status=403)
        assert action(a,member)["online"]==1
        action(a,member,"complete",403,**result)
        owner = join(a,pilot)
        def balance(w,key,status=200):
            return call(ROUTE+"regional",dict(worldId=w,action="mining_hold",hold="Ship/session"),
                        status,session=key,regional=True).get("inventory")
        frame=action(a,owner)
        transfer=dict(worldId=a,action="mine_to_hold",actor=wing,id="cargo",hold="Ship/session",
                      holdVersion=0,region="Jarnell Outer Belt",system="Jarnell",fieldId=field,
                      rock=1,expectedRemaining=1.,mineral="Olivine",capacityTonnes=2.,surveyTonnes=8.,
                      tonnes=1.125,catalogVersion=frame["catalogVersion"],asteroidDay=frame["asteroidDay"])
        paid=call(ROUTE+"regional",transfer,session=owner,regional=True)
        assert paid==call(ROUTE+"regional",transfer,session=owner,regional=True)
        assert balance(a,owner)["actor"]==pilot and balance(a,owner)["tonnes"]==1.125
        balance(a,member,409)
        assert balance(b,other)["tonnes"]==0.
        action(a,owner,"revoke",memberId=wing)
        action(a,member,status=403)
        join(a,wing,403)
        action(a,owner,"grant",memberId=wing)
        member = join(a,wing)
        replacement = join(a,wing)
        action(a,member,status=403)
        action(a,replacement,"leave")
        action(a,owner,"leave")
        saved = state/"campaigns"/a/"economy.json"
        paused = json.loads(saved.read_bytes())["payload"]["clock"]
        before = action(b,other)["economySeconds"]
        time.sleep(1.2)
        assert action(b,other)["economySeconds"] >= before+1
        owner = join(a,pilot)
        assert action(a,owner)["economySeconds"] < paused+.9
        print("Leader-only progression, duplicate debrief, disconnect, revocation, reconnect and clock pause passed.")

    with running(exe,data,state) as call:
        assert call("/v1/universe")["worldId"]==free["worldId"]
        action(a,owner,status=403)
        member = join(a,wing)
        owner = join(a,pilot)
        assert fleet(a,member)["owner"]=="pending" and fleet(free["worldId"])==start
        other = join(b,pilot)
        assert action(a,member)["campaign"]["missions"]==replies[0]["campaign"]["missions"]
        assert len(action(a,owner,"complete",**result)["campaign"]["missions"])==1
        assert not action(b,other)["campaign"]["missions"]
        assert belt(a,member)=={field: {"0":.75,"1":1.-1.125/8.}} and belt(b,other)=={field: {"0":.25}}
        action(a,owner,"revoke",memberId=wing)
        if "--expiry" in sys.argv:
            # No leave or application shutdown. Keep the second run alive.
            crashed = join(solo,pilot)
            start = action(solo,crashed)["economySeconds"]
            for _ in range(5):
                time.sleep(25)
                action(b,other)
            action(solo,crashed,status=403)
            resumed = join(solo,pilot)
            elapsed = action(solo,resumed)["economySeconds"]-start
            assert 119 <= elapsed < 123, elapsed
            assert action(b,other)["online"] == 1
            print("Expired session rejected. Disconnected branch advanced %.2f seconds." % elapsed)
        print("Restart restored members, campaign progress and both independent rock balances. Old tokens rejected.")

    with running(exe,data,state) as call:
        join(a,wing,403)
        assert balance(a,join(a,pilot))==paid["inventory"]
        print("Pilot-bound fractional inventory survived campaign restart with no cross-world credit")
        assert action(b,join(b,pilot))["worldId"]==b
    # A damaged primary must never restore an obsolete roster from backup.
    assert Path(str(saved)+".bak").exists()
    saved.write_text("invalid")
    with running(exe,data,state) as call:
        join(a,pilot,503)
        assert action(b,join(b,pilot))["worldId"]==b
        assert call("/v1/universe")["worldId"]==free["worldId"]
    print("A corrupt campaign failed closed without interrupting the other campaign or Freeverse.")


if __name__=="__main__":
    if not __debug__:
        raise SystemExit("Assertions required")
    with tempfile.TemporaryDirectory(prefix="ssw-session-") as tmp:
        run(*(Path(p).resolve() for p in sys.argv[1:4]), Path(tmp))

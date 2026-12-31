"""Offline sortie locking, losses, queue rotation and reserve allocation."""
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import sys
import tempfile
from timeline_audit import running

route = "/v2/campaigns/"


def test(exe, data, fixture, state):
    def join(name, status=200):
        return call(route+"join", dict(worldId=world, pilotId=name), status, graduate=name).get("session")

    def op(key, action="state", status=200, **kwargs):
        return call(route+action, dict(worldId=world, **kwargs), status, session=key).get("campaign")

    with running(exe, data, state) as call:
        call("/v1/commands", dict(action="bootstrap_npc", format="SSW-UE-NPC-1",
             sourceId="audit", handoffId="fixture", snapshot=json.loads(fixture.read_bytes())))
        world = call(route+"create", dict(campaignId="3", pilotId="host", mode="coop",
                     public=True), graduate="host")["worldId"]
        host = join("host")
        first = dict(missionId="Second Watch", attemptId="a", expectedStep=0)
        aircraft = ["F1", "F2"]
        op(host, "sortie", 400, aircraft=aircraft, ready=["F1"], **first)
        manifest = dict(first, aircraft=aircraft, ready=["F3", "F4", "F5"])
        flight = op(host, "sortie", **manifest)["sortie"]
        assert [r["control"] for r in flight["slots"]] == ["pilot", "ai"]
        join("wing", 409)
        op(host, "reserves", 409, attemptId="stale")
        with ThreadPoolExecutor(2) as pool:
            replies = list(pool.map(lambda _: op(host, "reserves", attemptId="a"), range(2)))
        assert replies[0] == replies[1]
        dispatched = op(host, "sortie", **manifest)["sortie"]
        assert dispatched["support"] == [dict(aircraft=h, control="ai") for h in ["F3", "F4"]]
        assert dispatched["ready"] == ["F5"] and dispatched["slots"] == flight["slots"]
        op(host, "complete", **first)
        op(host, "complete", **first)
        wing, extra = join("wing"), join("extra")
        second = dict(missionId="Patrol", attemptId="b", expectedStep=1)
        roster = op(host, "sortie", aircraft=aircraft, **second)
        assert roster["waiting"] == ["extra"]
        op(extra, "reserves", 403, attemptId="b")
        op(host, "reserves", 409, attemptId="b")
        op(host, "leave")
        join("host", 409)
        slots = op(wing)["sortie"]["slots"]
        assert [s["control"] for s in slots] == ["lost", "pilot"]
        op(wing, "complete", **second)
        host = join("host")
        third = dict(missionId="Guard", attemptId="c", expectedStep=2)
        roster = op(host, "sortie", aircraft=aircraft, ready=["F6"], **third)
        assert roster["sortie"]["slots"][0]["pilotId"] == "extra"
        assert len(op(extra, "reserves", attemptId="c")["sortie"]["support"]) == 1
        op(extra, "leave")
        op(host, "leave")
        history = op(wing)["sortieHistory"]
        assert len(history) == 3 and history[-1]["outcome"] == "lost"
        host = join("host")
        op(host, "sortie", 409, aircraft=aircraft, **third)
        op(host, "sortie", aircraft=aircraft, **dict(third, attemptId="d"))
    with running(exe, data, state) as call:
        saved = op(join("host"))
        assert len(saved["missions"]) == 2 and "sortie" not in saved
        assert saved["sortieHistory"][-1]["outcome"] == "lost"
        assert saved["sortieHistory"][0]["support"] == dispatched["support"]
        print("PASS locked rosters, AI fill, queue, losses, reserve race, debrief and restart")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        test(*map(Path, sys.argv[1:]), Path(tmp))

"""Phase 9.1. Exercise real Linux checkpoints in disposable worlds, sequentially.

Usage: python3 timeline_audit.py /path/to/FractalEconomy Content/GameData Saved/Automation/EconomyWireFixture.json
Never pass a save directory. This models distinct timelines with separate process starts,
not an API for clients to select a state directory or a concurrent hosting test.
"""
from contextlib import contextmanager
import json
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request


@contextmanager
def running(exe, data, state):
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        port = sock.getsockname()[1]
    # Never use an environment proxy or follow a redirect away from loopback.
    class NoRedirect(urllib.request.HTTPRedirectHandler):
        def redirect_request(self, *args):
            return None

    client = urllib.request.build_opener(urllib.request.ProxyHandler({}), NoRedirect())

    def call(path, body=None, expected=200, session=None, authority=True, graduate=None, regional=False):
        headers = {"Content-Type": "application/json"}
        if regional:
            headers["X-SSW-Regional"] = (state/"regional.key").read_text().strip()
        if graduate:
            headers["X-SSW-Graduate"] = graduate
        if session is not None:
            headers["X-SSW-Session"] = session
        if path != "/status" and authority:
            headers["X-SSW-Authority"] = (state/"authority.key").read_text().strip()
        req = urllib.request.Request(f"http://127.0.0.1:{port}" + path,
                                     None if body is None else json.dumps(body).encode(), headers)
        try:
            response = client.open(req, timeout=15)
        except urllib.error.HTTPError as error:
            response = error
        with response:
            assert response.status == expected, (path, response.status, expected)
            return json.load(response)

    call.endpoint = f"http://127.0.0.1:{port}"
    proc = subprocess.Popen([exe, "--data", data, "--state", state, "--port", str(port),
                             "--await-bootstrap"], stdout=subprocess.DEVNULL)
    try:
        for _ in range(400):
            if proc.poll() is not None:
                raise RuntimeError("Service did not start. Check the singleton lock.")
            try:
                call("/status")
                break
            except OSError:
                time.sleep(.05)
        else:
            raise TimeoutError("No heartbeat")
        yield call
    finally:
        if proc.poll() is None:
            proc.terminate()
        try:
            code = proc.wait(timeout=30)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
            raise
        assert code == 0, code


def audit(exe, data, fixture, root):
    field = json.loads((data/"Galaxy/asteroid_fields.json").read_bytes())["Jarnell Outer Belt"]["id"]
    seed = json.loads(fixture.read_bytes())
    cmd = "/v1/commands"
    route = "/v1/universe"
    belt = route + "/systems/Jarnell"
    worlds = {}
    # Reuse the same object, request ID and fixture in every world to expose aliasing.
    for name, fraction in (("legacy", .25), ("solo", .5), ("coop", .75)):
        with running(exe, data, root/name) as call:
            assert call(cmd, dict(action="bootstrap_npc", format="SSW-UE-NPC-1",
                                  sourceId="audit", handoffId="fixture", snapshot=seed))["ok"]
            world = call(route)
            assert not call(belt)["beltRemaining"]
            if worlds:
                call(cmd, worlds["legacy"][0], expected=400)
                assert not call(belt)["beltRemaining"]
            claim = dict(action="extract_asteroid", id="same-operation", worldId=world["worldId"],
                         catalogVersion=world["catalogVersion"], asteroidDay=world["asteroidDay"],
                         fieldId=field, rock=0, expectedRemaining=1., fraction=fraction)
            result = call(cmd, claim)
            assert result["remaining"] == 1 - fraction
            assert call(cmd, claim) == result
            worlds[name] = claim, result
        if name == "legacy":
            # Cold migration rehearsal. Preserve the original, including the recovery fence.
            shutil.copytree(root/name, root/"freeverse")
    assert len({c["worldId"] for c, _ in worlds.values()}) == 3
    assert len({c["catalogVersion"] for c, _ in worlds.values()}) == 1
    print("Three world IDs, one catalog. Foreign claims rejected, retries idempotent.")

    for name in ("freeverse", "coop", "solo", "legacy"):
        claim, result = worlds["legacy" if name == "freeverse" else name]
        with running(exe, data, root/name) as call:
            world = call(route)
            assert world["worldId"] == claim["worldId"]
            assert world["asteroidDay"] == claim["asteroidDay"], "UTC day rolled over, repeat audit"
            assert call(cmd, claim) == result
            assert call(belt)["beltRemaining"] == {field: {"0": result["remaining"]}}
            if name == "freeverse":
                # Only the disposable migrated copy gets a divergence.
                call(cmd, dict(claim, id="after-migration", expectedRemaining=.75, fraction=.25))
                assert call(belt)["beltRemaining"][field]["0"] == .5
        print(name, "restart OK, initial remaining", result["remaining"])
    print("Cold copy and offline rollback verified. No production state used.")


if __name__ == "__main__":
    if not __debug__:
        raise SystemExit("Assertions required")
    with tempfile.TemporaryDirectory(prefix="ssw-timeline-") as tmp:
        audit(*[Path(p).resolve() for p in sys.argv[1:]], Path(tmp))

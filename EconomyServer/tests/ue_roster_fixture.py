"""Start a disposable Linux service for the Windows NullRHI editor, loopback only."""
from pathlib import Path
import json
import socket
import subprocess
import sys
import tempfile
import time
import urllib.request

exe, data, fixture, exchange = map(Path, sys.argv[1:])
exchange.mkdir(exist_ok=False)
with tempfile.TemporaryDirectory(prefix="ssw-ue-") as tmp:
    state = Path(tmp)
    with socket.socket() as bind:
        bind.bind(("127.0.0.1", 0))
        port = bind.getsockname()[1]
    endpoint = f"http://127.0.0.1:{port}"
    proc = subprocess.Popen([exe, "--data", data, "--state", state,
                             "--port", str(port), "--await-bootstrap"])
    key = exchange/"authority.key"
    try:
        for _ in range(600):
            if proc.poll() is not None:
                raise RuntimeError("Local service exited")
            if (state/"regional.key").exists() and (state/"authority.key").exists():
                try:
                    with socket.create_connection(("127.0.0.1", port), timeout=1):
                        break
                except OSError:
                    pass
            time.sleep(.1)
        else:
            raise TimeoutError("No service")
        client = urllib.request.build_opener(urllib.request.ProxyHandler({}))
        token = (state/"authority.key").read_text().strip()
        payload = dict(action="bootstrap_npc", format="SSW-UE-NPC-1", sourceId="audit",
                       handoffId="roster", snapshot=json.loads(fixture.read_bytes()))
        request = urllib.request.Request(endpoint+"/v1/commands", data=json.dumps(payload).encode(),
                    headers={"Content-Type":"application/json","X-SSW-Authority":token})
        with client.open(request, timeout=30) as response:
            assert response.status==200
        key.write_text(token)
        (exchange/"regional.key").write_text((state/"regional.key").read_text().strip())
        config = dict(schema=1, revision=1, economy=dict(endpoint=endpoint, autoStartLocal=False))
        (exchange/"services.json").write_text(json.dumps(config))
        print("Fixture ready", endpoint, flush=True)
        for _ in range(3600):
            if (exchange/"stop").exists() or proc.poll() is not None:
                break
            time.sleep(.5)
    finally:
        key.unlink(missing_ok=True)
        (exchange/"regional.key").unlink(missing_ok=True)
        if proc.poll() is None:
            proc.terminate()
            proc.wait(timeout=20)

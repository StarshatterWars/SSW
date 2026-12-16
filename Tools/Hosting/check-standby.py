"""Check a private SG1 staging instance before any world handoff."""
import argparse
import json
import subprocess
import time
import urllib.error
import urllib.request


def fetch(path):
    with urllib.request.urlopen("http://127.0.0.1:17881/" + path, timeout=3) as response:
        return json.load(response)


def check():
    for attempt in range(60):
        try:
            status = fetch("status")
            break
        except OSError:
            if attempt == 59:
                raise
            time.sleep(.5)
    if status["npcAuthorityActive"] or not status["worldId"] or not fetch("livez")["live"]:
        raise RuntimeError("Expected a live standby without NPC authority")
    try:
        fetch("readyz")
    except urllib.error.HTTPError as error:
        if error.code != 503:
            raise
    else:
        raise RuntimeError("Unexpected readiness before bootstrap")
    listeners = subprocess.check_output(["ss", "-Hlnt", "sport = :17881"], text=True)
    if [line.split()[3] for line in listeners.splitlines()] != ["127.0.0.1:17881"]:
        raise RuntimeError("Expected one private IPv4 listener")
    print("Standby live, private, not accepting gameplay")
    return status["worldId"]


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--restart", action="store_true")
    args = parser.parse_args()
    world = check()
    if args.restart:
        subprocess.run(["systemctl", "restart", "ssw-economy.service"], check=True)
        if check() != world:
            raise RuntimeError("World identity changed during restart")
        print("Restart preserved world identity")

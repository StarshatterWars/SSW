#!/usr/bin/env bash
# Install beside LinuxServer under ~/.local/share/ssw/fractalverse.
set -euo pipefail
umask 077
cd -- "$(dirname -- "$0")"
binary="$PWD/LinuxServer/StarshatterWars/Binaries/Linux/FractalVerse"
[[ -x "$binary" && $EUID -ne 0 ]] || { echo 'Missing server or invalid user' >&2; exit 1; }
port=${1:-17880}
[[ $port =~ ^[1-9][0-9]{3,4}$ ]] && (( port >= 1024 && port <= 65535 )) || exit 2
state="$HOME/.local/state/ssw/fractalverse"
extra=()
if [[ ${3:-} == --flight-test ]]; then
    # The test server uses a separate checkpoint and a copy of a previously verified fixture.
    [[ "$port" == 17883 && -d "$HOME/fvcheck/legacy" ]] || exit 2
    state="$HOME/fvcheck/flight"
    extra=(-FractalVerseFlightProbe -FractalVerseImportLegacyPilots "-FractalVerseLegacySaveDir=$HOME/fvcheck/legacy" -FractalVerseTestSeconds=1200)
elif [[ ${3:-} == --practice ]]; then
    # Separate from both the persistent universe and the automated drone encounter.
    state="$state/practice"
    [[ -d "$state/legacy" ]] || { echo 'Missing practice pilot fixture' >&2; exit 2; }
    extra=(-FractalVerseImportLegacyPilots "-FractalVerseLegacySaveDir=$state/legacy")
elif [[ $# -gt 2 ]]; then
    exit 2
fi
mkdir -p "$state/world"
exec 9>>"$state/instance.lock"
flock -n 9 || { echo 'Local FractalVerse is already running.' >&2; exit 1; }

# WSL NAT has a separate loopback. Run the same pinned TLS client with
# independent state so it cannot replace the Windows client's bearer.
source_dir="$(wslpath -u "${2:?Missing Windows LocalAppData path}")/Fractal Dev Games"
link="$source_dir/SSW/NL"
LOCALAPPDATA="$state/link"
adapter="$LOCALAPPDATA/Fractal Dev Games/FractalEconomy/LocalEconomy"
tls="$LOCALAPPDATA/Fractal Dev Games/SSW/NL"
mkdir -p "$tls" "$adapter"
# Follow the same pinned private link selection as Launcher/EconomyMonitor.cs.
client="$link/economy_link.py"
expected=5bb2e2efe8e40f5f92bcf0d2b9cdd271150414c4c384c41b1e270c0cfda1e23c
if [[ -f "$link/economy_link_fv2.py" ]]; then
    client="$link/economy_link_fv2.py"
    expected=83a0eadd7411b66a97ebc1339318dec9acb54d22d56632dbc0616dc997e93ad0
fi
[[ $(sha256sum "$client" | cut -d' ' -f1) == "$expected" ]] || exit 3
host=$(python3 -I - "$source_dir" "$state" "$adapter" <<'PY'
import json,sys
from pathlib import Path
from urllib.parse import urlsplit
source,state,adapter=map(Path,sys.argv[1:])
def read(p): return p.read_text(encoding='utf-8-sig')
settings=json.loads(read(source/'SSW/service-endpoints.json'))
economy=settings['economy']
url=urlsplit(read(source/'SSW/NL/monitor.url').strip())
if economy.get('autoStartLocal') is not False or economy['endpoint'].rstrip('/')!='http://127.0.0.1:18981' or url.scheme!='https' or not url.hostname:
    sys.exit('Netherlands private link configuration required')
pin=json.loads(read(source/'FractalEconomy/LocalEconomy/client-world.json'))['worldId']
target=adapter/'client-world.json'
if target.exists() and json.loads(read(target))['worldId']!=pin:
    sys.exit('Economy world changed. Check the local binding.')
if not target.exists(): target.write_text(json.dumps(dict(worldId=pin)))
(state/'services.json').write_text(json.dumps(settings))
print(url.hostname)
PY
)
for f in client.crt client.key server.crt; do ln -sfn "$link/$f" "$tls/$f"; done
if python3 -I -c 'import zstandard' 2>/dev/null; then ln -sfn "$link/base.json" "$tls/base.json"; fi
ln -sfn "$adapter" "$state/adapter"
touch "$state/starting"
LOCALAPPDATA="$LOCALAPPDATA" python3 -I -B "$client" --host "$host" 9>&- >"$state/link.log" 2>&1 &
helper=$!
trap 'kill "$helper" 2>/dev/null || true' EXIT
for _ in {1..160}; do
    kill -0 "$helper" 2>/dev/null || { echo "Private link unavailable. See $state/link.log" >&2; exit 4; }
    if [[ "$adapter/authority.key" -nt "$state/starting" ]]; then break; fi
    sleep .25
done
[[ "$adapter/authority.key" -nt "$state/starting" ]] || exit 4
cd "$(dirname -- "$binary")"
"$binary" '/Game/Maps/Transition?game=/Script/StarshatterWars.FractalVerseGameMode' \
    "${extra[@]}" -server -SSWFractalVerseServer -MULTIHOME=127.0.0.1 "-port=$port" -unattended -nosound -NullRHI \
    -SSWLogging "-abslog=$state/server.log" "-FractalVerseSaveDir=$state/world" \
    "-SSWServicesConfig=$state/services.json" "-SSWEconomyStateDir=$state/adapter"

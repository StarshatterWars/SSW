#!/usr/bin/env bash
# Run the packaged universe on loopback with a separate, persistent WSL save.
set -euo pipefail
umask 077
root=$(cd -- "$(dirname -- "$0")/../.." && pwd)
archive=${1:-"$root/Build/FractalVerse"}
binary=$(realpath -m -- "$archive/LinuxServer/StarshatterWars/Binaries/Linux/FractalVerse")
if [[ ! -x $binary ]]; then
    echo "Missing executable: $binary" >&2
    exit 1
fi
if (( EUID == 0 )); then echo 'Run as your normal WSL user.' >&2; exit 1; fi
state=${XDG_STATE_HOME:-"$HOME/.local/state"}/ssw/fractalverse
mkdir -p "$state/world"
exec 9>"$state/instance.lock"
flock -n 9 || { echo 'Local FractalVerse is already running.' >&2; exit 1; }
printf '%s\n' '{"schema":1,"revision":1,"economy":{"endpoint":"http://127.0.0.1:18981","autoStartLocal":false}}' > "$state/local-only.json"
cd "$(dirname -- "$binary")"
exec "$binary" '/Game/Maps/Transition?game=/Script/StarshatterWars.FractalVerseGameMode' \
    -server -SSWFractalVerseServer -MULTIHOME=127.0.0.1 -port=17884 -unattended -nosound -NullRHI \
    -SSWLogging "-abslog=$state/server.log" "-FractalVerseSaveDir=$state/world" \
    "-SSWServicesConfig=$state/local-only.json" "-SSWEconomyStateDir=$state/adapter"

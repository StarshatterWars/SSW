#!/usr/bin/env bash
# Isolated connection capacity test. No pilot imports, local service or remote endpoint.
set -euo pipefail
umask 077
binary="$1/LinuxServer/StarshatterWars/Binaries/Linux/FractalVerse"
state="$HOME/fvcheck/load"
mkdir -p "$state"
exec 9>"$state/load.lock"
flock -n 9
mkdir "$state/world"
printf '%s' '{"schema":1,"revision":1,"economy":{"endpoint":"http://127.0.0.1:18989","autoStartLocal":false}}' > "$state/services.json"
cd "$(dirname "$binary")"
exec "$binary" '/Game/Maps/Transition?game=/Script/StarshatterWars.FractalVerseGameMode' \
    -server -SSWFractalVerseServer -MULTIHOME=127.0.0.1 -port=17883 -unattended -nosound -NullRHI \
    -SSWLogging "-abslog=$state/server.log" "-FractalVerseSaveDir=$state/world" \
    "-SSWServicesConfig=$state/services.json" "-SSWEconomyStateDir=$state/adapter" -FractalVerseTestSeconds=2400

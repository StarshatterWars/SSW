#!/usr/bin/env bash
# From the SSW root in WSL. Keep the worlds, the adapter and the server private.
set -euo pipefail
umask 077
root=$PWD
out=$(realpath "$1")
service=$(realpath "$2")
stage=$(realpath "${3:-Saved/PairCook/Stage/LinuxServer}")
test -f "$stage/StarshatterWars/Content/Paks/global.utoc"
[[ $(sha256sum < "$root/Binaries/Linux/FractalVerse") == $(sha256sum < "$stage/StarshatterWars/Binaries/Linux/FractalVerse") ]] || {
    echo "Restage the current FractalVerse build before testing" >&2
    exit 1
}
work=$(mktemp -d)
echo "$work" > "$out/workdir"
mkdir -p "$work/StarshatterWars/Binaries/Linux"
ln -s "$stage/Engine" "$work/Engine"
ln -s "$stage/StarshatterWars/Content" "$work/StarshatterWars/Content"
bin="$work/StarshatterWars/Binaries/Linux"
cp "$root/Binaries/Linux/FractalVerse" "$stage/StarshatterWars/Binaries/Linux/"*.so "$bin/"
chmod +x "$bin/FractalVerse"
export LOCALAPPDATA="$work/state"
python3 -B EconomyServer/tests/ue_roster_fixture.py "$service" "$root/Content/GameData" \
  "$root/Saved/Automation/EconomyWireFixture.json" "$work/adapter" > "$out/fixture.log" 2>&1 &
fixture=$!
cleanup() {
    if [[ -d "$work/adapter" ]]; then touch "$work/adapter/stop"; fi
    wait "$fixture" || true
}
trap cleanup EXIT
for i in {1..240}; do
    kill -0 "$fixture"
    [[ -s "$work/adapter/services.json" ]] && break
    sleep .5
done
test -s "$work/adapter/services.json"
instance=$(cat /proc/sys/kernel/random/uuid)
cd "$bin"
./FractalVerse '/Game/Maps/Transition?game=/Script/StarshatterWars.FractalVerseGameMode' \
    -server -SSWFractalVerseServer -MULTIHOME=127.0.0.1 -port=17883 -unattended -nosound -NullRHI \
    -SSWLogging "-abslog=$out/server.log" "-UserDir=$work/user" -SSWOfflinePair -NoEOS -NoSteam -NoAnalytics \
    "-SSWServicesConfig=$work/adapter/services.json" "-SSWEconomyStateDir=$work/adapter" \
    -ini:Engine:[OnlineSubsystem]:DefaultPlatformService=NULL -ini:Engine:[OnlineSubsystemEOS]:bEnabled=false \
    "-FractalVerseInstance=$instance" -FractalVerseTestSeconds=420 > "$out/stdout.log" 2>&1 &
pid=$!
while kill -0 "$pid" 2>/dev/null; do
    if [[ -e "$out/stop" ]]; then
        status=$(find "$work/user" -type f -path '*/OfflinePair/*/status.json' -print -quit)
        if [[ -n "$status" ]]; then
            printf '%s' "$instance" > "$(dirname "$status")/shutdown.request"
        else
            kill -TERM "$pid" || true
        fi
        break
    fi
    sleep 1
done
wait "$pid"

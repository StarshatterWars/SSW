#!/usr/bin/env bash
# Supply a tested native Release executable. Never include live state or credentials.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
binary=$(realpath "$1")
target=$(realpath -m "$2")
[[ -x "$binary" && ! -e "$target" ]] || { echo "Choose an executable and a new archive path" >&2; exit 1; }
"$binary" --version
stage=$(mktemp -d)
trap 'rm -rf -- "$stage"' EXIT
install -m755 "$binary" "$stage/FractalEconomy"
files=(
    Awards/awards.json
    Awards/marakan.json
    Systems/sys.json
    Weapons/wep.json
    Ships/default_fits.json
    Ships/missile_stores.json
    Cargo/mining_crystals.json
    Cargo/mining_drones.json
    Cargo/mining_fittings.json
    Production/fleet_repairs.json
    Production/station_services.json
    Guilds/guilds.json
    Cargo/credit_pricing.json
    Ships/store_clothing.json
    Ships/store_equipment.json
    Agents/mission_rewards.json
    Agents/agents.json
    Agents/dynamic_jobs.json
    Agents/mission_titles.json
    Skills/skills.json
    Skills/skillbooks.json
    Skills/advanced_skillbooks.json
    Skills/training.json
    Galaxy/terrain_regions.json
    Cargo/cargo.json
    Cargo/recipes.json
    Cargo/background_mining.json
    Cargo/economy.json
    Cargo/transaction_fees.json
    Production/facilities.json
    Production/factories.json
    Production/blueprints.json
    Production/blueprint_services.json
    Production/carrier_fighter_sales.json
    Galaxy/galaxy.json
    Galaxy/farcasters.json
    Galaxy/asteroid_fields.json
    Ships/ships.json
    Ships/commerce.json
)
# Universe::register_fleets reads every navy, including independent factions.
for roster in "$root"/Content/GameData/Campaigns/OOB/*.json; do
    files+=("Campaigns/OOB/${roster##*/}")
done
for asset in "${files[@]}"; do
    install -Dm644 "$root/Content/GameData/$asset" "$stage/GameData/$asset"
done
for license in JSON-LICENSE.MIT HTTPLIB-LICENSE manifest.json; do
    install -Dm644 "$root/EconomyServer/third_party/$license" "$stage/Licenses/$license"
done
cd "$stage"
find FractalEconomy GameData Licenses -type f -print0 | sort -z | xargs -0 sha256sum > SHA256SUMS
tar -czf "$target" FractalEconomy GameData Licenses SHA256SUMS

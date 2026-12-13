"""Survey a mirrored 80-aircraft storage plan against the Deck 14 slab."""
import json
from pathlib import Path

from shapely.geometry import Polygon, box
from shapely.ops import unary_union

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'Saved/Automation/OrionDeck121314SlabTopology.json'
OUTPUT = ROOT / 'ArtSource/Assets/Orion/Wayfinding/DeckPlans/OrionAftAircraftStorage.json'


def build_plan():
    topology = json.loads(SOURCE.read_text())['14']['pieces']
    floor = unary_union([
        Polygon([(x / 100, y / 100) for x, y in triangle])
        for piece in topology for triangle in piece['triangles']
    ]).buffer(.01)

    def footprint(x0, x1, y0, y1, side):
        return box(x0, min(y0 * side, y1 * side), x1, max(y0 * side, y1 * side))

    banks = []
    for side, name in ((-1, 'Port'), (1, 'Starboard')):
        stalls = [
            footprint(x, x + 40, y, y + 38, side)
            for y in (151, 223, 295) for x in range(-602, -381, 44)
        ]
        stalls = stalls[:-2]
        aisles = [
            footprint(-610, -342, y, y + 34, side) for y in (189, 261)
        ]
        cross_aisle = footprint(-342, -290, 189, 295, side)
        lift = footprint(-330, -290, 189, 223, side)
        for shape in [*stalls, *aisles, cross_aisle, lift]:
            assert floor.covers(shape), (name, shape.bounds)
        assert all(a.intersection(b).area == 0 for i, a in enumerate(stalls) for b in stalls[i + 1:])
        assert all(stall.intersection(route).area == 0
                   for stall in stalls for route in [*aisles, cross_aisle, lift])
        banks.append({
            'side': name,
            'stalls_per_tier': [list(stall.bounds) for stall in stalls],
            'taxi_aisles': [list(aisle.bounds) for aisle in (*aisles, cross_aisle)],
            'fighter_lift_footprint': list(lift.bounds),
        })

    shuttle_banks = []
    for side, name in ((-1, 'Port'), (1, 'Starboard')):
        berths = [footprint(x, x + 90, 86, 146, side) for x in range(140, 590, 90)]
        lift = footprint(590, 680, 86, 146, side)
        for berth in berths:
            assert floor.covers(berth), (name, berth.bounds)
        shuttle_banks.append({
            'side': name,
            'berths': [list(berth.bounds) for berth in berths],
            'lift_footprint_m': [90, 60],
            'deck_14_lift_candidate': list(lift.bounds) if floor.covers(lift) else None,
        })

    launch_starts = json.loads(
        (ROOT / 'Content/GameData/FlightDecks/Orion.json').read_text()
    )['fighter_starts']
    paired_lifts = []
    for deck_index, side in ((0, 'Starboard'), (1, 'Port')):
        starts = sorted((row for row in launch_starts if row['deck_index'] == deck_index),
                        key=lambda row: row['slot_index'])
        assert len(starts) == 2 and starts[0]['x'] == starts[1]['x']
        # Keep the forward edge 0.1 m behind the existing x=715.5 m bulkhead.
        x = 670.4
        assert all(abs(row['x'] / 100 - x) + 29.04 / 2 < 45 for row in starts)
        y0, y1 = sorted(row['y'] / 100 for row in starts)
        y = (y0 + y1) / 2
        # The Thunderbolt is the widest fighter of this wing at quarter scale.
        fighter_span = 22.43
        zodiac_length, zodiac_span = 79.24, 47.81
        pair_width = y1 - y0 + fighter_span
        assert pair_width < 60 and zodiac_length < 90 and zodiac_span < 60
        paired_lifts.append({
            'side': side,
            'platform_bounds': [x - 45, y - 30, x + 45, y + 30],
            'fighter_slots': [row['slot_index'] for row in starts],
            'fighter_pair_mode': {'minimum_side_margin_m': round((60 - pair_width) / 2, 2)},
            'zodiac_mode': {
                'center_m': [x, y],
                'minimum_end_margin_m': round((90 - zodiac_length) / 2, 2),
                'minimum_side_margin_m': round((60 - zodiac_span) / 2, 2),
            },
        })

    installed_fighter_stalls = 6
    tiers = 2
    new_fighter_stalls = tiers * sum(len(bank['stalls_per_tier']) for bank in banks)
    shuttle_stalls = sum(len(bank['berths']) for bank in shuttle_banks)
    assert (installed_fighter_stalls + new_fighter_stalls, shuttle_stalls) == (70, 10)
    return {
        'units': 'carrier-local meters',
        'bounds_order': ['min_x', 'min_y', 'max_x', 'max_y'],
        'deck': 14,
        'lower_tier_floor_z': -55,
        'upper_tier_floor_z': None,
        'tiers': tiers,
        'existing_fighter_stalls': installed_fighter_stalls,
        'proposed_fighter_stalls': new_fighter_stalls,
        'fighter_clear_height_target_m': 12,
        'zodiac_clear_height_target_m': 20,
        'proposed_zodiac_berths': shuttle_stalls,
        'target_capacity': installed_fighter_stalls + new_fighter_stalls + shuttle_stalls,
        'status': 'Deck 14 footprint study. Shaft locations, turning and vertical clearance are unverified.',
        'banks': banks,
        'zodiac_banks': shuttle_banks,
        'proposed_launch_lifts': {
            'platform_m': [90, 60],
            'allocation': 'One per side, with two fighter slots or one centered Zodiac',
            'clear_height_target_m': 20,
            'sides': paired_lifts,
        },
        'validation_pending': [
            'Hull section and headroom at the upper tier',
            'Measure gear-down and canopy-open envelopes, including the Zodiac turret',
            'Fit separate Zodiac storage lift shafts and tow routes clear of the fighter routes',
            'Survey the shared launch lift envelope across the launch bulkhead and all deck cutouts',
            'Verify two-fighter taxi sequencing and the centered Zodiac exit',
            'Routes from lift doors to the existing fighter transfer passages',
            'Protected engineering circulation and shaft geometry',
        ],
    }


if __name__ == '__main__':
    OUTPUT.write_text(json.dumps(build_plan(), indent=2) + '\n')

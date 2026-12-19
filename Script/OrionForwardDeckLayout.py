"""White-box room reservations, in Orion launch presentation meters.

Each box is (aft X, forward X, port Y, starboard Y, finished floor Z, headroom).
The reservations avoid replacing the existing flight decks, cutout window rooms,
fighter passage and accommodations. Deck elevations marked here for the first
time are review elevations pending the ship-wide lift and stair design.
"""

# Phase 7a review reservation. Keep the full-height propulsion void open.
DECK_10_FLOOR_M = 1.858252861
ENGINEERING_CLEAR_WALK_M = 3.0
ENGINEERING_GALLERY_M = (-936, -749, 23, 32, DECK_10_FLOOR_M, 4.5)
# Reserve rail and support space beyond the clear walking lane.
ENGINEERING_CATWALK_M = (-936, -749, 23.5, 23.5 + ENGINEERING_CLEAR_WALK_M, DECK_10_FLOOR_M, 4.5)

ZONES = (
    (1, 'Forward bridge command gallery', (18, 78, -32, 32, 173.6, 4.2), 'command'),
    (2, 'Forward main bridge', (18, 78, -37, 37, 165.6, 5.0), 'command'),
    (3, 'Forward bridge fleet operations', (-5, 82.9, -34.1, 34.1, 144.1, 12.5), 'command'),
    (1, 'Aft stellar observatory and observation lounge', (-717, -682, -32, 32, 204.5, 4.0), 'rec'),
    (2, 'Aft command offices, briefing and watch station', (-717, -682, -32, 32, 197.0, 7.0), 'command'),
    (3, 'Dorsal command connector', (-679, 132, -3, 3, 161.0, 3.7), 'command'),
    (3, 'Command offices and briefing rooms', (-639, -614, -12, 12, 161.0, 3.7), 'command'),
    (3, 'Forward command lift lobby', (104, 126, -10, 10, 165.6, 4.0), 'command'),
    (4, 'Navigation and fleet communications', (-676, -472, -14, 14, 109., 4.4), 'command'),
    (4, 'Carrier operations and intelligence', (-466, -214, -14, 14, 109., 4.4), 'command'),
    (4, 'Conference rooms and duty offices', (-208, 152, -14, 14, 109., 4.4), 'command'),
    (5, 'Flight operations administration', (-675, -399, -24, 24, 72., 5.0), 'flight'),
    (5, 'Pilot briefing and simulator suites', (-393, 125, -24, 24, 72., 5.0), 'flight'),
    (5, 'Flight planning and training classrooms', (131, 703, -24, 24, 72., 5.0), 'flight'),
    (6, 'Secondary medical and casualty staging', (-675, -205, -24, 24, 51., 5.0), 'crew'),
    (6, 'Stores and fleet services', (-199, 403, -24, 24, 51., 5.0), 'crew'),
    (6, 'Materials and instrumentation research labs', (76, 214, 29, 56, 51., 4.5), 'crew'),
    (6, 'Flight medicine and life sciences labs', (76, 214, -56, -29, 51., 4.5), 'crew'),
    (6, 'Environmental services', (409, 872, -22, 22, 51., 4.0), 'support'),
    (7, 'Department offices and crew training', (-675, 19, -27, 27, 38., 4.5), 'crew'),
    (7, 'Supply handling and distribution', (25, 993, -26, 26, 38., 4.5), 'support'),
    (8, 'Port forward window recreation', (471, 619, -170, -123, 28.25, 6.0), 'rec'),
    (8, 'Starboard forward window recreation', (471, 619, 123, 170, 28.25, 6.0), 'rec'),
    (8, 'Port observation bar and lounge', (505, 546, -164, -144, 28.25, 4.5), 'rec'),
    (8, 'Starboard observation bar and lounge', (505, 546, 144, 164, 28.25, 4.5), 'rec'),
    (8, 'Crew recreation support and lockers', (38, 449, -39, 39, 28.25, 4.5), 'rec'),
    (9, 'Port forward window recreation', (471, 619, -170, -123, 18.30, 6.0), 'rec'),
    (9, 'Starboard forward window recreation', (471, 619, 123, 170, 18.30, 6.0), 'rec'),
    (9, 'Port crew bar and lounge', (549, 590, -164, -144, 18.30, 4.5), 'rec'),
    (9, 'Starboard crew bar and lounge', (549, 590, 144, 164, 18.30, 4.5), 'rec'),
    (9, 'Crew commons, games and exercise', (38, 449, -39, 39, 18.30, 4.5), 'rec'),
    (10, 'Crew lounge and quiet rooms', (314, 542, -36, 36, DECK_10_FLOOR_M, 3.6), 'crew'),
    (11, 'Crew services expansion reserve', (313, 543, -82, -37, -2.341747139, 3.6), 'crew'),
    (12, 'Uniform issue, laundry and storage', (313, 543, 37, 82, -6.541747139, 3.6), 'crew'),
    (12, 'Power distribution and environmental plant', (312, 542, -78, -43, -6.541747139, 3.6), 'support'),
    (13, 'Launch support, outboard shops', (547, 665, 107, 145, -20.341747139, 10.0), 'flight'),
    (14, 'Fighter transfer and maintenance', (5, 546, -27, 27, -55., 28.0), 'flight'),
    (14, 'Bulk cargo storage and receiving', (717, 838, -43, -10, -55., 16.0), 'support'),
    (14, 'Refrigerated stores and freight marshalling', (717, 838, 10, 43, -55., 16.0), 'support'),
    (None, 'Aft propulsion engineering and damage control', (-946, -737, -33, 33, -24., 48.), 'support'),
    (10, 'Main Engineering inspection and service galleries', ENGINEERING_GALLERY_M, 'support'),
    (None, 'Bridge lift and enclosed stair core', (-676, -664, -5, 5, 159., 44.), 'circulation'),
    (None, 'Midships lift and enclosed stair core', (86, 100, -7, 7, -7., 172.), 'circulation'),
    (None, 'Forward lift and enclosed stair core', (566, 582, -7, 7, -21., 126.), 'circulation'),
    (None, 'Aft machinery lift and service stairs', (-846, -831, -12, -3, -24., 49.), 'circulation'),
)

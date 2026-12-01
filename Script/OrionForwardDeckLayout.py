"""White-box room reservations, in Orion launch presentation meters.

Each box is (aft X, forward X, port Y, starboard Y, finished floor Z, headroom).
The reservations avoid replacing the existing flight decks, cutout window rooms,
fighter passage and accommodations. Deck elevations marked here for the first
time are review elevations pending the ship-wide lift and stair design.
"""

ZONES = (
    (1, 'Bridge command gallery', (-717, -682, -32, 32, 204.5, 4.0), 'command'),
    (2, 'Bridge operations hall', (-717, -682, -32, 32, 197.0, 7.5), 'command'),
    (3, 'Dorsal command connector', (-679, 132, -3, 3, 161.0, 3.7), 'command'),
    (3, 'Command offices and briefing rooms', (-639, -614, -12, 12, 161.0, 3.7), 'command'),
    (3, 'Forward command lift lobby', (44, 126, -15, 15, 161.0, 4.0), 'command'),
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
    (8, 'Crew recreation support and lockers', (38, 449, -39, 39, 28.25, 4.5), 'rec'),
    (9, 'Port forward window recreation', (471, 619, -170, -123, 18.30, 6.0), 'rec'),
    (9, 'Starboard forward window recreation', (471, 619, 123, 170, 18.30, 6.0), 'rec'),
    (9, 'Crew commons, games and exercise', (38, 449, -39, 39, 18.30, 4.5), 'rec'),
    (10, 'Crew lounge and quiet rooms', (314, 542, -36, 36, 1.858252861, 3.6), 'crew'),
    (11, 'Crew services expansion reserve', (313, 543, -82, -37, -2.341747139, 3.6), 'crew'),
    (12, 'Uniform issue, laundry and storage', (313, 543, 37, 82, -6.541747139, 3.6), 'crew'),
    (12, 'Power distribution and environmental plant', (312, 542, -78, -43, -6.541747139, 3.6), 'support'),
    (13, 'Launch support, outboard shops', (547, 665, 107, 145, -20.341747139, 10.0), 'flight'),
    (14, 'Fighter transfer and maintenance', (5, 546, -27, 27, -55., 28.0), 'flight'),
    (14, 'Bulk cargo storage and receiving', (717, 838, -43, -10, -55., 16.0), 'support'),
    (14, 'Refrigerated stores and freight marshalling', (717, 838, 10, 43, -55., 16.0), 'support'),
    (None, 'Aft propulsion engineering and damage control', (-946, -737, -33, 33, -24., 48.), 'support'),
    (None, 'Engineering inspection and service galleries', (-936, -749, 23, 32, 1., 4.5), 'support'),
    (None, 'Bridge lift and enclosed stair core', (-676, -664, -5, 5, 159., 44.), 'circulation'),
    (None, 'Midships lift and enclosed stair core', (86, 100, -7, 7, -7., 172.), 'circulation'),
    (None, 'Forward lift and enclosed stair core', (566, 582, -7, 7, -21., 126.), 'circulation'),
    (None, 'Aft machinery lift and service stairs', (-846, -831, -12, -3, -24., 49.), 'circulation'),
)

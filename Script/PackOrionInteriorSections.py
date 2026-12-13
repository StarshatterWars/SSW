"""Keep fixed rooms in the layout and write public rooms into soft-referenced packages."""
from collections import defaultdict
from bisect import bisect_right
from math import floor
import re
from statistics import median
import unreal


def pack_interior(layout, placements, signs=None):
    if signs is None:
        signs = layout.get_editor_property('interior_signs')
    frame_signs = defaultdict(lambda: defaultdict(list))
    for sign in signs:
        match = re.fullmatch(r'D(\d\d)-F(\d\d)-C(?:\s.*)?', str(sign.get_editor_property('text')).strip())
        if match:
            p = sign.get_editor_property('transform').translation
            frame_signs[int(match[1])][int(match[2])].append(p)

    deck_floors = [
        (1,17360), (1,20450), (2,16560), (2,19700), (3,14410), (4,10900),
        (5,7200), (6,5100), (7,3800), (8,2825), (9,1830), (10,185.8252861),
        (11,-234.1747139), (12,-654.1747139), (13,-2034.1747139), (13,-4300), (14,-5500),
    ]
    # Use the standard authored crossings on decks with incomplete sign coverage.
    standard = {i:x*100 for i,x in enumerate((550,450,329,220,73,-39,-170,-325,-480,-650), 1)}
    slices = {}
    cells = defaultdict(list)
    fixed = []
    for placement in placements:
        cls = placement.get_editor_property('room_class')
        defaults = unreal.get_default_object(cls) if cls else None
        name = cls.get_name() if cls else ''
        if (not defaults or defaults.get_editor_property('interior_doors')
                or defaults.get_editor_property('has_monitor') or 'OfficerQuarters' in name or 'Briefing' in name):
            fixed.append(placement)
            continue
        p = placement.get_editor_property('transform').translation
        height = floor(p.z/400)
        if height not in slices:
            deck, deck_z = min(deck_floors, key=lambda entry: abs(entry[1] - p.z))
            crossings = standard.copy()
            for frame, points in frame_signs.get(deck, {}).items():
                locations = [point.x for point in points if 80 < point.z-deck_z < 440]
                if locations:
                    crossings[frame] = median(locations)
            slices[height] = sorted(set(crossings.values()))
        lane = -1 if p.y < -600 else 1 if p.y > 600 else 0
        cells[(bisect_right(slices[height], p.x), lane, height)].append(placement)

    assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    folder = '/Game/Models/Orion/LaunchBay/InteriorSections'
    refs = []
    for cell, rooms in sorted(cells.items()):
        name = 'DA_OrionRooms_' + '_'.join(('N' if n < 0 else 'P') + str(abs(n)) for n in cell)
        path = f'{folder}/{name}'
        section = assets.load_asset(path) if assets.does_asset_exist(path) else None
        if not section:
            factory = unreal.DataAssetFactory()
            cls = unreal.load_class(None, '/Script/StarshatterWars.OrionRoomSection')
            assert cls
            factory.set_editor_property('data_asset_class', cls)
            section = tools.create_asset(name, folder, cls, factory)
        assert section
        if section.get_editor_property('rooms') != rooms:
            section.set_editor_property('rooms', rooms)
            assert assets.save_loaded_asset(section)
        ref = unreal.OrionRoomSectionReference()
        ref.set_editor_property('cell', unreal.IntVector(*cell))
        ref.set_editor_property('asset', section)
        refs.append(ref)

    layout.set_editor_property('officer_quarters', fixed)
    layout.set_editor_property('interior_sections', refs)
    frame_slices = []
    for height, boundaries in sorted(slices.items()):
        slice = unreal.OrionRoomFrameSlice()
        slice.set_editor_property('height_index', height)
        slice.set_editor_property('frame_boundaries', boundaries)
        frame_slices.append(slice)
    layout.set_editor_property('interior_frame_slices', frame_slices)
    unreal.log(f'ORION_ASYNC_SECTIONS_PACKED packages={len(refs)} '
               f'rooms={sum(map(len, cells.values()))} fixed={len(fixed)}')


if __name__ == '__main__':
    assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
    layout = unreal.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
    assert layout
    rooms = layout.get_editor_property('officer_quarters')
    assert not layout.get_editor_property('interior_sections'), 'Use the full layout exporter to repack an existing bake.'
    pack_interior(layout, rooms)
    assert assets.save_loaded_asset(layout)
    unreal.SystemLibrary.quit_editor()

"""Fit usable wall stations into open bays in Orion's baked Deck 5-14 room sections.

Use -OrionCommandOnly to select Deck 5. Run via Unreal Python with -OrionFitWrite to apply. Without the flag this checks
the saved inventory and reports candidate changes without saving any assets.
"""
from collections import Counter
import json
import math
from pathlib import Path
import unreal as u

root = Path(u.Paths.project_dir())
plans = root / 'ArtSource/Assets/Orion/Wayfinding/DeckPlans'
index_path = plans / 'OrionRoomIndex.json'
doc = json.loads(index_path.read_text(encoding='utf8'))
sealed = json.loads((plans / 'OrionMachineRooms.json').read_text())
write = '-OrionFitWrite' in u.SystemLibrary.get_command_line()
assets = u.EditorAssetLibrary
V = u.Vector

def prop(obj, key):
    return obj.get_editor_property(key)

def limits(points):
    return min(p.x for p in points), min(p.y for p in points), max(p.x for p in points), max(p.y for p in points)

def clear(area, others):
    a,b,c,d = area
    return all(a >= x1 or c <= x0 or b >= y1 or d <= y0 for x0,y0,x1,y1 in others)

def footprint(item):
    box = prop(item, 'mesh').get_bounding_box()
    t = prop(item, 'transform')
    pts = [t.transform_location(V(x,y,z)) for x in (box.min.x,box.max.x)
           for y in (box.min.y,box.max.y) for z in (box.min.z,box.max.z)]
    if min(p.z for p in pts) > 230 or max(p.z for p in pts) < 2:
        return None
    return limits(pts)

def recipe(label):
    label = label.lower()
    if label in ('medical triage', 'medbay'):
        return ['TransitBench', 'ClinicalDisposalBin']
    if label in ('crew lounge', 'quiet rooms', 'recreation lockers', 'crew services', 'deck crew support',
                 'engineering crew services', 'training', 'crew admin'):
        return ['TransitBench', 'TransitBench']
    if label in ('duty offices','records','planning','freight office','research lab'):
        return ['StraightConsole', 'TransitBench']
    if any(key in label for key in ('maintenance','workshop','power distribution','environmental plant','support shop')):
        return ['FlightMaintenanceBench','ServiceRack','PartsCase']
    if any(key in label for key in ('stores','supply','cargo','receiving','equipment store','spares','laundry','uniform issue')):
        return ['ServiceRack','CargoCrate','PartsCase'] if 'medical' not in label else ['ServiceRack','ClinicalDisposalBin']
    return []

# Native interaction axis for the imported mesh in degrees. Cases have bilateral access.
front = {'TransitBench':90, 'FlightMaintenanceBench':90, 'ServiceRack':90,
         'StraightConsole':180, 'ClinicalDisposalBin':90, 'PartsCase':90, 'CargoCrate':90}
models = {}
for kind in front:
    sub = 'Equipment/LowerDeckIndustrial' if kind in ('PartsCase','CargoCrate') else 'RoomEquipment'
    models[kind] = u.load_asset('/Game/Models/Orion/' + sub + '/SM_Orion' + kind)
    assert models[kind], kind

layout = u.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
by_pos = {}
sections = {}
for ref in prop(layout,'interior_sections'):
    cell = prop(ref,'cell')
    suffix = '_'.join(('N' if n<0 else 'P') + str(abs(n)) for n in (cell.x,cell.y,cell.z))
    section = u.load_asset('/Game/Models/Orion/LaunchBay/InteriorSections/DA_OrionRooms_' + suffix)
    rows = list(prop(section,'rooms'))
    sections[section] = rows
    for i, row in enumerate(rows):
        pos = prop(row,'transform').translation
        by_pos[tuple(round(v) for v in (pos.x,pos.y,pos.z))] = (section,i,row)

changed = set()
counts = Counter()
inspected = Counter()
reviews = {}
report = []
for deck in ([5] if '-OrionCommandOnly' in u.SystemLibrary.get_command_line() else range(5,15)):
    data = doc['decks'][str(deck)]
    actors = {a['actor']:a for a in data['authored_room_actors']}
    for room in data['rooms']:
        kinds = recipe(room['name'])
        if deck == 5:
            kinds = {
                'Briefing': ['StraightConsole', 'TransitBench'],
                'Planning': ['StraightConsole', 'ServiceRack', 'StraightConsole', 'ServiceRack'],
                'Duty offices': ['StraightConsole', 'ServiceRack', 'ServiceRack', 'StraightConsole'],
                'Crew services': ['TransitBench', 'StraightConsole', 'TransitBench', 'ServiceRack'],
                'Training': ['StraightConsole', 'TransitBench', 'TransitBench', 'StraightConsole'],
            }.get(room['name'], [])
        if not kinds or not room.get('authored_room_actors') or room.get('sublevel') or not room.get('bounds'):
            continue
        actor = actors[room['authored_room_actors'][0]]
        key = tuple(round(v) for v in actor['origin_cm'])
        if key not in by_pos:
            continue
        section,i,row = by_pos[key]
        t = prop(row,'transform')
        if prop(row,'unfurnished') or (t.scale3d - V(1,1,1)).length() > .001:
            continue
        items = list(prop(row,'furnishings')) or list(prop(u.get_default_object(prop(row,'room_class')),'furnishings'))
        if not items: continue
        def local(x,y):
            return t.inverse_transform_location(V(x*100,y*100,t.translation.z))
        def rect(bounds):
            l,b,r,top = bounds
            return limits([local(x,y) for x in (l,r) for y in (b,top)])
        left,low,right,high = rect(room['bounds'])
        door = local(*room['door'])
        if min(right-left,high-low) < 575: continue
        occupied = [b for item in items if (b:=footprint(item))]
        occupied += [rect(zone['bounds_m']) for zone in sealed if zone['room']==room['code']]
        # Maintain a two-metre end-to-end route from the actual door and an unblocked cross aisle.
        mx,my = (left+right)/2,(low+high)/2
        cross = min(abs(door.x-left),abs(door.x-right)) < min(abs(door.y-low),abs(door.y-high))
        cx,cy = (mx,door.y) if cross else (door.x,my)
        occupied.extend([(cx-105,low,cx+105,high),(left,cy-105,right,cy+105),
                         (door.x-180,door.y-180,door.x+180,door.y+180)])
        inspected[deck] += 1
        old = room.get('wall_stations',[])
        for entry in old:
            assert any(prop(item,'mesh') == models[entry['model']] and
                       (prop(item,'transform').translation - V(*entry['pivot_cm'])).length()<.2 and
                       abs(math.remainder(prop(item,'transform').rotation.rotator().yaw-entry['yaw'],360)) < .1
                       for item in items), room['code']
        if old: continue
        stations = []
        for n,kind in enumerate(kinds):
            mesh = models[kind]
            b = mesh.get_bounds()
            for side in ((-1,1) if n%2==0 else (1,-1)):
                yaw = (180 if side>0 else 0) - front[kind]
                transform = u.Transform(rotation=u.Rotator(yaw=yaw))
                ex,ey = (b.box_extent.y,b.box_extent.x) if yaw%180 else (b.box_extent.x,b.box_extent.y)
                x = (right if side>0 else left) - side*(ex+44)
                for dy in (.23,.77,.35,.65,.14,.86):
                    y = low + (high-low)*dy
                    if not (low+38+ey < y < high-38-ey): continue
                    # Include the standing operator, not just the model bounds.
                    area = (x-ex-18-(98 if side>0 else 0), y-ey-22,
                            x+ex+18+(98 if side<0 else 0), y+ey+22)
                    if not clear(area, occupied): continue
                    transform.translation = V(x,y,b.box_extent.z)-transform.transform_location(b.origin)
                    piece = u.OrionQuarterProp()
                    piece.set_editor_properties(dict(mesh=mesh,transform=transform,collision=True))
                    bounds = footprint(piece)
                    assert bounds and clear(bounds,occupied) and left<bounds[0]<bounds[2]<right
                    assert -side*math.cos(math.radians(yaw+front[kind])) > .999
                    pivot = transform.translation
                    stations.append(dict(model=kind,yaw=yaw,pivot_cm=[round(v,2) for v in (pivot.x,pivot.y,pivot.z)]))
                    items.append(piece)
                    occupied.append(area)
                    counts[deck] += 1
                    reviews.setdefault(deck, [deck, section.get_path_name(), i, round(x-side*305),round(y),155,round(x),round(y),84])
                    break
                else: continue
                break
        if not stations: continue
        row.set_editor_property('furnishings',items)
        changed.add(section)
        room['wall_stations'] = stations
        actor['contents'] = [dict(asset=k,count=v) for k,v in sorted(Counter(prop(item,'mesh').get_path_name() for item in items).items())]
        actor['section'] = section.get_path_name()
        report.append((deck,room['code'],room['name'],len(stations)))
u.log('ORION FIT ' + str((dict(inspected),dict(counts),len(report),len(changed))))
if report:
    (root/'Saved/OrionFitCandidates.json').write_text(json.dumps(report,indent=2))
    (root/'Saved/OrionFitReview.csv').write_text(''.join(','.join(map(str,r))+'\n' for r in reviews.values()))
if write and changed:
    for section in changed:
        section.set_editor_property('rooms',sections[section])
        assert assets.save_loaded_asset(section,False)
    index_path.write_text(json.dumps(doc,indent=2,ensure_ascii=False)+'\n',encoding='utf8')

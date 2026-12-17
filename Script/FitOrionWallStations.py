"""Fit usable wall stations into open bays in Orion's baked Deck 5-14 room sections.

Use -OrionPartitions for permanent sight screens on Decks 6-14.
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
infill = '-OrionInfill' in u.SystemLibrary.get_command_line()
station_key='return_stations' if infill else 'wall_stations'
workpods = '-OrionDutyDesks' in u.SystemLibrary.get_command_line()
if workpods:
    station_key='duty_desks'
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
    if label in ('communal heads','communal head','locker room'):
        return ['Locker','Locker','TransitBench','TransitBench']
    if label in ('officers quarters','crew berths'):
        return ['Locker','Locker','TransitBench','VerticalDisplay']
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
front.update(VerticalDisplay=90,Locker=90)
models = {}
for kind in front:
    sub = 'Equipment/LowerDeckIndustrial' if kind in ('PartsCase','CargoCrate') else 'RoomEquipment'
    path = ('/Game/SciFiOrionMarsLivingQuarters/Meshes/BedroomMeshes/SM_BedroomCloset'
            if kind=='Locker' else '/Game/Models/Orion/' + sub + '/SM_Orion' + kind)
    models[kind] = u.load_asset(path)
    assert models[kind], kind

if workpods:
    ops = '/Game/OrionMarsOperations/Meshes/Furniture/SM_'
    for kind, suffix in [('Desk','OfficeDesk_V2'),('Seat','ChairV4'),('Tablet','TabletComputer')]:
        models[kind] = u.load_asset(ops+suffix)
        assert models[kind]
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

partition_mode = '-OrionPartitions' in u.SystemLibrary.get_command_line()
panels = []
if partition_mode:
    import sys
    sys.path.insert(0, str(root / 'Script'))
    from OrionPartitions import screens
    sys.path.pop(0)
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
            }.get(room['name'], kinds)
        if infill:
            # Place paired work/issue stations on the return walls. The lateral
            # aisle and approach to the door are already reserved below.
            label = room['name'].lower()
            if label in ('training','planning','duty offices','crew services','research lab','crew admin'):
                kinds = ['StraightConsole','ServiceRack','VerticalDisplay','StraightConsole',
                         'ServiceRack','VerticalDisplay']
            elif label in ('medbay','medical triage','maintenance','workshops','supply stores'):
                kinds = ['ServiceRack','FlightMaintenanceBench' if label in ('maintenance','workshops') else 'StraightConsole',
                         'VerticalDisplay','ServiceRack']
            elif label in ('communal heads','communal head','locker room'):
                kinds = ['Locker','TransitBench','Locker','Locker','TransitBench','Locker']
            elif label in ('service stores','stores','records','medical stores','crew support'):
                kinds = ['ServiceRack','PartsCase','ServiceRack','StraightConsole']
            elif label in ('officers quarters','crew berths','junior officer quarters','senior officer quarters'):
                kinds = ['Locker','TransitBench','Locker','StraightConsole']
            elif label=='briefing':
                kinds = ['VerticalDisplay','StraightConsole','VerticalDisplay','TransitBench']
            elif label in ('crew lounge','recreation lockers','quiet rooms','games arcade','billiards','fleet bar','card casino'):
                kinds = ['TransitBench','VerticalDisplay','TransitBench','TransitBench']
            else:
                kinds = []
        if partition_mode:
            if deck < 6 or room['name'].lower() in ('briefing','training','officers club','crew mess','officers mess'):
                continue
            kinds = ['screen']
        if workpods and (deck != 5 or room['name'].lower() not in ('duty offices','records','planning','crew admin')):
            continue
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
        solid_count = len(occupied)
        occupied.extend([(cx-105,low,cx+105,high),(left,cy-105,right,cy+105),
                         (door.x-180,door.y-180,door.x+180,door.y+180)])
        inspected[deck] += 1
        if partition_mode:
            if len(room['authored_room_actors']) != 1:
                continue
            planned = screens((left,low,right,high), (door.x,door.y), occupied[:solid_count])
            previous = room.get('partitions_local_cm', [])
            if previous:
                assert previous == [list(map(round, area)) for area in planned], room['code']
            for a,b,c,d in planned:
                assert clear((a,b,c,d),occupied) and d-b == 18
                center = t.transform_location(V((a+c)/2,(b+d)/2,0))
                panels.append((center, t.rotation.rotator().yaw, c-a, room['code']))
                counts[deck] += 1
            if planned:
                room['partitions_local_cm'] = [list(map(round, area)) for area in planned]
            continue
        occupied.extend(tuple(area) for area in room.get('partitions_local_cm', []))
        old = room.get(station_key,[])
        for entry in old:
            assert any(prop(item,'mesh') == models[entry['model']] and
                       (prop(item,'transform').translation - V(*entry['pivot_cm'])).length()<.2 and
                       abs(math.remainder(prop(item,'transform').rotation.rotator().yaw-entry['yaw'],360)) < .1
                       for item in items), room['code']
        if old: continue
        stations = []
        if workpods:
            # A seated operator looks toward the cross aisle. Reserve the
            # chair pullback, desk and side approach as one footprint.
            for side in (-1,1):
                for end in (-1,1):
                    y = cy + end*240
                    for dx in (345, 490, 260, 600):
                        x = cx + side*dx
                        area = (x-168, y-200 if end<0 else y-82,
                                x+168, y+200 if end>0 else y+82)
                        if not (left+45<area[0] and area[2]<right-45 and low+45<area[1] and area[3]<high-45
                                and clear(area,occupied)):
                            continue
                        for kind,dy,z,w,d,h,yaw in (
                                ('Desk',0,0,218,85,84,90*end-90),
                                ('Seat',96,0,62,62,100,90-90*end),
                                ('Tablet',23,84,32,23,4,90*end-90)):
                            mesh = models[kind]
                            b = mesh.get_bounds()
                            e = b.box_extent
                            tform = u.Transform(rotation=u.Rotator(yaw=yaw), scale=V(w/2/e.x,d/2/e.y,h/2/e.z))
                            tform.translation = V(x,y+end*dy,z+h/2)-tform.transform_location(b.origin)
                            piece = u.OrionQuarterProp()
                            piece.set_editor_properties(dict(mesh=mesh,transform=tform,collision=h>=30))
                            assert clear(footprint(piece),occupied)
                            items.append(piece)
                            stations.append(dict(model=kind,yaw=yaw,pivot_cm=[round(v,2) for v in tform.translation.to_tuple()]))
                            counts[deck] += 1
                        occupied.append(area)
                        break
        for n,kind in enumerate([] if workpods else kinds):
            mesh = models[kind]
            b = mesh.get_bounds()
            for side in ((-1,1) if n%2==0 else (1,-1)):
                yaw = (180 if side>0 else 0) - front[kind]
                transform = u.Transform(rotation=u.Rotator(yaw=yaw))
                ex,ey = (b.box_extent.y,b.box_extent.x) if yaw%180 else (b.box_extent.x,b.box_extent.y)
                x = (right if side>0 else left) - side*(ex+44)
                # Infill across the beam, using free space at the rear first.
                if infill:
                    yaw=(270 if side>0 else 90)-front[kind]
                    transform=u.Transform(rotation=u.Rotator(yaw=yaw))
                    ex,ey=(b.box_extent.y,b.box_extent.x) if yaw%180 else (b.box_extent.x,b.box_extent.y)
                for dy in (.23,.77,.35,.65,.14,.86):
                    if infill:
                        x=left+(right-left)*dy
                        y=(high if side>0 else low)-side*(ey+48)
                        if not left+45+ex < x < right-45-ex: continue
                        area=(x-ex-30,y-ey-24-(115 if side>0 else 0),
                              x+ex+30,y+ey+24+(115 if side<0 else 0))
                    else:
                        y = low + (high-low)*dy
                        if not (low+38+ey < y < high-38-ey): continue
                        area = (x-ex-18-(98 if side>0 else 0), y-ey-22,
                                x+ex+18+(98 if side<0 else 0), y+ey+22)
                    if not clear(area, occupied): continue
                    transform.translation = V(x,y,b.box_extent.z)-transform.transform_location(b.origin)
                    piece = u.OrionQuarterProp()
                    piece.set_editor_properties(dict(mesh=mesh,transform=transform,collision=True))
                    bounds = footprint(piece)
                    assert bounds and clear(bounds,occupied) and left<bounds[0]<bounds[2]<right
                    assert low<bounds[1]<bounds[3]<high
                    axis=math.sin if infill else math.cos
                    assert -side*axis(math.radians(yaw+front[kind])) > .999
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
        room[station_key] = stations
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

if partition_mode:
    # The shell loads before the section handles. The screens remain visible
    # even when nearby room furnishings are evicted.
    assert panels
    cube = assets.load_asset('/Engine/BasicShapes/Cube')
    groups = list(prop(layout, 'mesh_groups'))
    layers = [
        ('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel', 120, 240, 18, True),
        ('/Game/Models/Orion/CommonRooms/M_OrionVendingNavy', 111, 12, 18.6, False),
        ('/Game/Models/Orion/CommonRooms/M_OrionVendingGunmetal', 7, 14, 20, False),
    ]
    added = 0
    for path, z, height, thickness, collision in layers:
        mat = assets.load_asset(path)
        assert mat and cube
        def key(mount):
            pos = mount.translation
            return tuple(round(v, 2) for v in (pos.x,pos.y,pos.z,mount.rotation.rotator().yaw,
                                               mount.scale3d.x,mount.scale3d.y,mount.scale3d.z))
        existing = {key(m) for g in groups if prop(g,'mesh') == cube and
                    list(prop(g,'materials')) == [mat] and prop(g,'walk_collision') == collision
                    for m in prop(g,'transforms')}
        mounts = [u.Transform(location=center+V(0,0,z), rotation=u.Rotator(yaw=yaw),
                              scale=V(width/100,thickness/100,height/100))
                  for center,yaw,width,code in panels]
        assert len({key(m) for m in mounts}) == len(mounts)
        missing = [m for m in mounts if key(m) not in existing]
        if missing:
            group = u.OrionLaunchMeshGroup()
            group.set_editor_properties(dict(mesh=cube,transforms=missing,materials=[mat],walk_collision=collision))
            groups.append(group)
            added += len(missing)
    u.log(f'ORION SCREENS {dict(counts)} rooms={len(set(r[3] for r in panels))} new_instances={added}')
    if write and added:
        layout.set_editor_property('mesh_groups',groups)
        assert assets.save_loaded_asset(layout,False)
        index_path.write_text(json.dumps(doc,indent=2,ensure_ascii=False)+'\n',encoding='utf8')

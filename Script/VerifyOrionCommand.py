"""Read back the cooked-source upper rooms and verify the actual axes and station targets."""
import json
from math import hypot
from pathlib import Path
import unreal as u

assets = u.get_editor_subsystem(u.EditorAssetSubsystem)
layout = assets.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
units = json.loads((Path(u.Paths.project_dir())/'ArtSource/Assets/Orion/Hull/UpperFit.json').read_text())
sections = {r.get_editor_property('asset').get_name() for r in layout.get_editor_property('interior_sections')
            if r.get_editor_property('asset')}
chairs = {'SM_ChairV4': -1, 'Fenris_Bridge_Prop_Seat01_01': 1}
targets = {'SM_OfficeDesk_V2','SM_OrionEnlistedTable'}

def verify(items):
    seats = []
    tables = []
    for mesh,t in items:
        n = mesh.get_name()
        c = t.transform_location(mesh.get_bounds().origin)
        if n in targets:
            tables.append(c)
        if n in chairs:
            d = t.transform_location(u.Vector(0,chairs[n],0))-t.translation
            seats.append((c,d))
    for c,d in seats:
        v = min(tables,key=lambda p:(p-c).length())-c
        along = (v.x*d.x+v.y*d.y)/hypot(d.x,d.y)
        cross = abs(v.x*d.y-v.y*d.x)/hypot(d.x,d.y)
        assert 85 < along < 125 and cross < 165, (c,d,v)
    return len(seats)

total = count = 0
signals = set()
cores = []
for r in units:
    assert r['section'] in sections, r
    section = assets.load_asset('/Game/Models/Orion/LaunchBay/InteriorSections/'+r['section'])
    pos = u.Vector(*r['center_m'])*100
    rooms = [p for p in section.get_editor_property('rooms')
             if (p.get_editor_property('transform').translation-pos).length()<.1]
    assert len(rooms)==1,r
    props = rooms[0].get_editor_property('furnishings')
    assert len(props)==r['props'],r
    if r['fit']=='core':
        cores.append(r['center_m'])
        slots=set()
        walls=set()
        for p in props:
            mesh=p.get_editor_property('mesh')
            t=p.get_editor_property('transform')
            b=mesh.get_bounds()
            c=t.transform_location(b.origin)
            bank=1 if c.y>0 else -1
            for x in (-1,1):
                for y in (-1,1):
                    v=t.transform_location(b.origin+b.box_extent*u.Vector(x,y,0))
                    assert 74.99<=bank*v.y<=160.01 and abs(v.x)<=374.01,v
            if p.get_editor_property('collision'):
                assert mesh.get_name()=='Cube'
                walls.add(bank)
            else:
                assert 'ServerRack' in mesh.get_name()
                assert t.transform_direction(u.Vector(1,0,0)).y*bank<-.99
                slots.add((bank,round(c.x),round(c.z)))
        assert len(props)==146 and len(slots)==144 and walls=={-1,1}
    if r['fit']=='signals':
        location=tuple(r['center_m'])
        assert location not in signals and len(props)==18,r
        signals.add(location)
        # Measure actual transformed bounds, including the protruding displays.
        sides = {-1: [], 1: []}
        for p in props:
            mesh=p.get_editor_property('mesh')
            t=p.get_editor_property('transform')
            b=mesh.get_bounds()
            sign=1 if t.transform_location(b.origin).x>0 else -1
            sides[sign].append(mesh.get_name())
            for x in (-1,1):
                for y in (-1,1):
                    v=t.transform_location(b.origin+b.box_extent*u.Vector(x,y,0))
                    assert 55 <= sign*v.x <= 400.1 and abs(v.y)<=260.1,(r,mesh.get_name(),v)
        for names in sides.values():
            assert len(names)==9 and sum(n in chairs for n in names)==1,r
            assert sum(n in targets for n in names)==1,r
            assert sum('Screen' in n for n in names)==1,r
            assert sum('ServiceRack' in n for n in names)==1,r
    count += verify((p.get_editor_property('mesh'),p.get_editor_property('transform')) for p in props)
    total += len(props)
bridge = []
for g in layout.get_editor_property('mesh_groups'):
    m = g.get_editor_property('mesh')
    if not m or m.get_name() not in chairs.keys() | targets:
        continue
    for t in g.get_editor_property('transforms'):
        v = t.transform_location(m.get_bounds().origin)
        if 16560<v.z<16700 and 5200<v.x<7900 and abs(v.y)<1900:
            bridge.append((m,t))
assert verify(bridge)==20
assert cores==[[-558,20,109]]
assert signals=={(x,side*y,z) for side in (-1,1) for x,y,z in
                 [(-709,22,197),(-693,22,197),(22,11,145.45),(56,11,145.45)]}
assert set(r['deck'] for r in units)==set(range(1,6))
u.log(f'UpperFit verified {len(units)} placements, {total} props, {count+20} seat directions')

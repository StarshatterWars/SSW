"""Reload and check the actual saved F10 collision footprints and light coverage."""
from pathlib import Path
import json
import unreal as u

def verify():
    data=json.loads((Path(u.Paths.project_dir())/'ArtSource/Assets/Orion/Wayfinding/DeckPlans/OrionD11Aft.json').read_text())
    layout=u.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
    def key(v):
        return tuple(round(c,1) for c in (v.x,v.y,v.z))
    expected=set(map(tuple,data['fixture_cm']))
    found=[]
    for f in layout.get_editor_property('lights'):
        k=key(f.get_editor_property('position'))
        if k in expected:
            assert f.get_editor_property('intensity')>=4200 and f.get_editor_property('radius')>=1490
            found.append(k)
    assert len(found)==len(expected)==252 and set(found)==expected
    props=0
    boxes=[]
    for name in data['sections']:
        sec=u.load_asset('/Game/Models/Orion/LaunchBay/InteriorSections/'+name)
        rooms=[r for r in sec.get_editor_property('rooms') if r.get_editor_property('transform').translation.x==-71100]
        assert len(rooms)==1
        origin=rooms[0].get_editor_property('transform').translation
        for p in rooms[0].get_editor_property('furnishings'):
            props+=1
            m=p.get_editor_property('mesh')
            assert m
            if not p.get_editor_property('collision'):continue
            b=m.get_bounds()
            t=p.get_editor_property('transform')
            corners=[origin+t.transform_location(b.origin+b.box_extent*u.Vector(x,y,0)) for x in (-1,1) for y in (-1,1)]
            boxes.append((min(c.x for c in corners),min(c.y for c in corners),max(c.x for c in corners),max(c.y for c in corners)))
    assert props==1406
    samples=set()
    for s in (-1,1):
        for y in (30,67,103,144):
            for x in range(-817,-640 if y==144 else -583):samples.add((100*x,s*100*y))
        for x in (-817,-767,-704,-641,-584):
            for y in range(30,104 if x==-584 else 145):samples.add((100*x,s*100*y))
    for x,y in samples:
        assert not any(a-250<x<c+250 and b-250<y<d+250 for a,b,c,d in boxes),(x,y)
        assert any((x-a)**2+(y-b)**2+296**2<1490**2 for a,b,_ in found),(x,y)
    u.log(f'F10 verified {props} pieces, {len(found)} lights, {len(samples)} aisle points with 5 m clearance and floor in range')
verify()

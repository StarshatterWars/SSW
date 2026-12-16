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
    machines={}
    seen=set()
    boxes=[]
    feet=[]
    racks=[]
    for name in data['sections']:
        sec=u.load_asset('/Game/Models/Orion/LaunchBay/InteriorSections/'+name)
        rooms=[r for r in sec.get_editor_property('rooms') if r.get_editor_property('transform').translation.x==-71100]
        assert len(rooms)==1
        origin=rooms[0].get_editor_property('transform').translation
        for p in rooms[0].get_editor_property('furnishings'):
            props+=1
            m=p.get_editor_property('mesh')
            assert m
            if m.get_name() in ('SM_OrionTableMount','SM_OrionServiceRack'):
                tr=p.get_editor_property('transform')
                bound=m.get_bounds()
                point=origin+tr.transform_location(bound.origin)
                bottom=point.z-bound.box_extent.z*tr.scale3d.z-origin.z
                if m.get_name()=='SM_OrionTableMount':
                    assert abs(bottom)<.02
                    feet.append(point)
                else:
                    assert abs(bottom-2.4)<.02
                    racks.append(point)
            if not p.get_editor_property('collision'):continue
            b=m.get_bounds()
            t=p.get_editor_property('transform')
            if '/Equipment/MachineShop/' in m.get_path_name():
                name=m.get_name()
                machines[name]=machines.get(name,0)+1
                c=origin+t.transform_location(b.origin)
                station=min(data['shops'],key=lambda r:abs(c.x-100*r['center_m'][0])+abs(c.y-100*r['center_m'][1]))
                s=station['aisle_side']
                assert abs((c.y-100*station['center_m'][1])*s-b.box_extent.y-32)<.1
                assert (t.transform_location(u.Vector(0,1,0))-t.translation).y*s>.999
                assert (t.scale3d-u.Vector(1,1,1)).length()<.001
                assert abs(c.z-b.box_extent.z-origin.z)<.1
                assert all(m.get_material(i).get_path_name().startswith('/Game/Models/Orion/') for i in range(len(m.static_materials)))
                assert all(abs(c.x-x)>b.box_extent.x+dx or abs(c.y-y)>b.box_extent.y+dy for x,y,dx,dy in seen)
                seen.add((c.x,c.y,b.box_extent.x,b.box_extent.y))
            corners=[origin+t.transform_location(b.origin+b.box_extent*u.Vector(x,y,0)) for x in (-1,1) for y in (-1,1)]
            boxes.append((min(c.x for c in corners),min(c.y for c in corners),max(c.x for c in corners),max(c.y for c in corners)))
    assert len(machines)==6 and len(seen)==132 and len(data['shops'])==44
    u.log('Aft shop hardware '+str(machines))
    assert len(racks)==132 and len(feet)==528 and props==1846
    for r in racks:
        assert sum(abs(abs(f.x-r.x)-44)<.1 and abs(abs(f.y-r.y)-53)<.1 for f in feet)==4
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

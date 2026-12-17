"""Fit Orion static logistics scenery. Pass -VerifyLogistics for read-only validation."""
from collections import Counter
from pathlib import Path
import unreal as u, json
root=Path(u.Paths.project_dir())
plans=root/'ArtSource/Assets/Orion/Wayfinding/DeckPlans'
data=json.loads((plans/'OrionDeckPackPlacement.json').read_text())
source=plans/'OrionRoomIndex.json'
document=json.loads(source.read_text(encoding='utf-8'))
index=document['decks']
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
layout=assets.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
sections=[]
for ref in layout.get_editor_property('interior_sections'):
    obj=ref.get_editor_property('asset')
    assert obj
    sections.append((obj,'rooms',list(obj.get_editor_property('rooms'))))
sections.append((layout,'officer_quarters',list(layout.get_editor_property('officer_quarters'))))
def bounds(f):
    b=f.get_editor_property('mesh').get_bounding_box()
    t=f.get_editor_property('transform')
    pts=[t.transform_location(u.Vector(x,y,z)) for x in (b.min.x,b.max.x) for y in (b.min.y,b.max.y) for z in (b.min.z,b.max.z)]
    return [round(op(getattr(pt,k) for pt in pts),2) for op in (min,max) for k in 'xyz']
def room_at(deck,r):
    x,y=r['door']
    if deck in ('6','7'):
        y+=r['side']  # Store templates are inset one metre from the doorway.
    anchor=u.Vector(100*x,100*y,index[deck]['floor_z_cm'])
    matches=[(obj,key,group,p) for obj,key,group in sections for p in group if (p.get_editor_property('transform').translation-anchor).length()<2]
    assert len(matches)==1,(r['code'],len(matches))
    return matches[0]

# Door-local centimeters and yaw. Keep the central aisle clear.
targets={
    'D12-P-07': [["AircraftTug",920,422,90]],
    'D12-S-08': [["AircraftTug",-920,422,90],["SupplyCrate",910,426,0]],
    'D12-S-06': [["SupplyCrate",-911,527,0],["SupplyCrate",856,462,90]],
    'D12-P-02': [["SupplyCrate",-831,427,0]],
    'D13-S-01': [["MissileCrate",-705,430,0],["MissileCrate",-820,430,0],["MissileCrate",-935,430,0],["SupplyCrate",911,527,0]],
    'D13-P-04': [["MissileCrate",705,430,180],["MissileCrate",820,430,180],["MissileCrate",935,430,180],["SupplyCrate",-911,427,0]],
    'D14-P-04': [["SupplyCrate",-856,472,90]],
    'D14-S-10': [["SupplyCrate",-856,472,90]],
    'D14-P-03': [["SupplyCrate",911,517,0]],
    'D14-S-09': [["SupplyCrate",-911,527,0]],
    'D06-P-03': [["SupplyCrate",710,500,0]],
    'D06-S-04': [["SupplyCrate",-710,500,0]],
    'D07-P-05': [["SupplyCrate",710,500,0]],
    'D07-S-06': [["SupplyCrate",-710,500,0]],
}
verify='-VerifyLogistics' in u.SystemLibrary.get_command_line()
prefix='/Game/Models/Orion/Equipment/Logistics/SM_Orion'
models={n:assets.load_asset(prefix+n) for n in ('SupplyCrate','AircraftTug','MissileCrate')}
for mesh in models.values():
    assert mesh and all(s.material_interface for s in mesh.get_editor_property('static_materials'))
    geom=mesh.get_editor_property('body_setup').get_editor_property('agg_geom')
    assert any(geom.get_editor_property(k) for k in ('box_elems','convex_elems'))

def path(f):
    return f.get_editor_property('mesh').get_path_name()

def signature(items):
    return [(path(f),str(f.get_editor_property('transform').translation.to_tuple()),
             round(f.get_editor_property('transform').rotation.rotator().yaw)%360,
             f.get_editor_property('collision'),bounds(f)) for f in items]

changed=set()
report={}
for code, entries in targets.items():
    deck=str(int(code[1:3]))
    r=next(r for r in data[deck]['rooms'] if r['code']==code)
    obj,key,group,p=room_at(deck,r)
    items=list(p.get_editor_property('furnishings'))
    base=[f for f in items if not path(f).startswith(prefix)]
    if not base:
        template=u.get_default_object(p.get_editor_property('room_class'))
        base=list(template.get_editor_property('furnishings'))
        assert base,code
    old=[f for f in items if path(f).startswith(prefix)]
    additions=[]
    x0,y0,x1,y1=r['bounds']
    width=(x1-x0)*50
    depth=(y1-y0)*100
    report[code]=dict(room=r['name'],placements=[])
    for name,x,y,yaw in entries:
        f=u.OrionQuarterProp()
        t=u.Transform(location=u.Vector(x,y,0),rotation=u.Rotator(yaw=yaw))
        f.set_editor_properties(dict(mesh=models[name],collision=True,transform=t))
        a,b,c,d,e,h=bounds(f)
        assert -width+18<=a and d<=width-18 and b>=18 and e<=depth-18,(code,name,bounds(f))
        assert (a>=135 or d<=-135) and abs(c)<1 and h<=200
        for other in base+additions:
            l,m,n,o,q,s=bounds(other)
            assert n>=h+5 or s<=5 or l>=d+18 or o<=a-18 or m>=e+18 or q<=b-18,(code,name,path(other))
        additions.append(f)
        pos=p.get_editor_property('transform').transform_location(t.translation)
        report[code]['placements'].append(dict(model=name,origin_cm=[round(v,2) for v in pos.to_tuple()],
                                              local_yaw=yaw,local_bounds_cm=bounds(f)))
    if signature(old)!=signature(additions):
        assert not verify,code
        p.set_editor_property('furnishings',base+additions)
        changed.add(obj.get_path_name())
    room=next(row for row in index[deck]['rooms'] if row['code']==code)
    actor=next(a for a in index[deck]['authored_room_actors'] if a['actor']==room['authored_room_actors'][0])
    contents=[v for v in actor['contents'] if not v['asset'].startswith(prefix)]
    contents.extend(dict(asset=k,count=v) for k,v in sorted(Counter(map(path,additions)).items()))
    assert not verify or sorted(contents,key=lambda v:v['asset'])==sorted(actor['contents'],key=lambda v:v['asset']),code
    if not verify:
        actor['contents']=contents

# Flight staging and recovery share the launch sill datum, below the
# service room floor. Park outboard of the through lanes and elevator pads.
floor=index['13']['floor_z_cm']
pads=[]
for side,sign in (('Port',-1),('Starboard',1)):
    for station,x,y,yaw in (('Ready',68400,8600,180),('Recovery',-45100,28200,0)):
        pads.append(dict(station=station,side=side,origin_cm=[x,sign*y,floor],yaw=yaw))
tug=models['AircraftTug']
groups=list(layout.get_editor_property('mesh_groups'))
parking=[g for g in groups if g.get_editor_property('mesh')==tug]
assert len(parking)<=1
transforms=[u.Transform(location=u.Vector(*pad['origin_cm']),rotation=u.Rotator(yaw=pad['yaw'])) for pad in pads]
for t in transforms:
    for lift in layout.get_editor_property('fighter_lift_positions'):
        assert abs(t.translation.x-lift.x)>2500 or abs(t.translation.y-lift.y)>2000
matches=bool(parking and parking[0].get_editor_property('walk_collision') and
             list(parking[0].get_editor_property('transforms'))==transforms)
if not matches:
    assert not verify,'Flight tug parking'
    g=u.OrionLaunchMeshGroup()
    g.set_editor_properties(dict(mesh=tug,walk_collision=True,chase_row=-1,transforms=transforms))
    layout.set_editor_property('mesh_groups',[v for v in groups if v.get_editor_property('mesh')!=tug]+[g])
    changed.add(layout.get_path_name())

# Wall-mounted task lighting follows the existing fixture visibility and duty cycle.
# The recovery bay roof is 20 m above the deck, so use the side bulkhead.
trim=assets.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorCeilingCharcoal')
lens=assets.load_asset('/Game/Models/Orion/Corridors/M_OrionCeilingLens_Emissive')
cube=assets.load_asset('/Engine/BasicShapes/Cube')
assert trim and lens and cube
lamps=list(layout.get_editor_property('lights'))
groups=list(layout.get_editor_property('mesh_groups'))
for pad in pads:
    sign=1 if pad['side']=='Starboard' else -1
    recovery=pad['station']=='Recovery'
    wall=29337.4 if recovery else 8945
    height=520 if recovery else 385
    x=pad['origin_cm'][0]
    offsets=(-620,620) if recovery else (-320,320)
    for dx in offsets:
        position=u.Vector(x+dx,sign*(wall-(730 if recovery else 245)),floor+height-65)
        intensity,radius=(36000,1670) if recovery else (9500,930)
        found=[l for l in lamps if (l.get_editor_property('position')-position).length()<1]
        if not found:
            assert not verify,pad
            light=u.OrionLaunchLight()
            light.set_editor_properties(dict(position=position,intensity=intensity,radius=radius))
            lamps.append(light)
            changed.add(layout.get_path_name())
        else:
            assert len(found)==1 and found[0].get_editor_property('intensity')==intensity and found[0].get_editor_property('radius')==radius
    for material,depth,size in ((trim,10,(2.6,.20,.52)),(lens,22,(2.4,.04,.34))):
        ts=[u.Transform(location=u.Vector(x+dx,sign*(wall-depth),floor+height),scale=u.Vector(*size)) for dx in offsets]
        present=[g for g in groups if g.get_editor_property('mesh')==cube and
                 list(g.get_editor_property('materials'))==[material] and list(g.get_editor_property('transforms'))==ts]
        if not present:
            assert not verify,pad
            g=u.OrionLaunchMeshGroup()
            g.set_editor_properties(dict(mesh=cube,materials=[material],walk_collision=False,chase_row=-1,transforms=ts))
            groups.append(g)
            changed.add(layout.get_path_name())
        else:
            assert len(present)==1
if layout.get_path_name() in changed:
    layout.set_editor_property('lights',lamps)
    layout.set_editor_property('mesh_groups',groups)

for obj,key,group in sections:
    if obj.get_path_name() in changed:
        obj.set_editor_property(key,group)
        assert assets.save_loaded_asset(obj,False)
for file,doc in ((source,document),(plans/'OrionLogistics.json',report),(plans/'OrionTugParking.json',pads)):
    content=json.dumps(doc,ensure_ascii=False,indent=2)+'\n'
    if verify:
        assert json.loads(file.read_text(encoding='utf-8'))==doc
    elif not file.exists() or file.read_text(encoding='utf-8')!=content:
        file.write_text(content,encoding='utf-8')
u.log(f'LOGISTICS_OK verify={verify} changed={len(changed)} rooms={len(report)}')

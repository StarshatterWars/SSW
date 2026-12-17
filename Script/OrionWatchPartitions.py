"""Check or bake 18 cm Orion partitions. Run after the upper deck and logistics fits."""
from pathlib import Path
import json
import unreal as u

root = Path(u.Paths.project_dir())
plans = root / 'ArtSource/Assets/Orion/Wayfinding/DeckPlans'
layout = u.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
cube = u.load_asset('/Engine/BasicShapes/Cube')
steel = u.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
trim = u.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorCeilingCharcoal')
edge = u.load_asset('/Game/Models/Orion/Corridors/M_OrionCeilingPipe_BrushedSteel')
assert all((layout, cube, steel, trim, edge))
options = u.SystemLibrary.get_command_line().split()
save = '-FitWatchPartitions' in options
check = '-VerifyWatchPartitions' in options
V = u.Vector
get = lambda o, name: o.get_editor_property(name)
groups = list(get(layout,'mesh_groups'))
lights = list(get(layout,'lights'))
panels, rails, caps, records = [], [], [], []
def panel(deck, room, x,y,z,length,h):
    records.append(dict(deck=deck,room=room,center_cm=[x,y,z+h/2],size_cm=[18,length,h]))
    def box(dst,dx,dy,dz,w,l,height):
        dst.append(u.Transform(location=V(x+dx,y+dy,z+dz),scale=V(w/100,l/100,height/100)))
    box(panels,0,0,h/2,18,length,h)
    for dz,height in ((10,20),(112,10),(h-7,14)):
        box(rails,0,0,dz,19,length-8,height)
    for side in (-1,1):
        box(caps,0,side*(length/2-2),h/2,20,4,h)
for side in (-1,1):
    for x in (-71480,-70370,-68720):
        panel(2,'Aft watch',x,side*2160,19700,540,254)
shops=json.loads((plans/'OrionDeckPackPlacement.json').read_text())['13']
for r in shops['rooms']:
    x,y=r['door']
    for offset in (-430,430):
        panel(13,r['code'],x*100+offset,y*100+r['side']*500,shops['floor'],360,248)
assert len(panels)==18

# Only replace this generator's three complete groups, identified by their anchors.
lens=u.load_asset('/Game/Models/Orion/Corridors/M_OrionCeilingLens_Emissive')
old_lens=lens
folder='/Game/Models/Orion/Corridors'
name='M_OrionWatchDiffuser'
path=folder+'/'+name
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
if not assets.does_asset_exist(path) and save:
    mat=u.AssetToolsHelpers.get_asset_tools().create_asset(name,folder,u.Material,u.MaterialFactoryNew())
    mat.set_editor_property('shading_model',u.MaterialShadingModel.MSM_UNLIT)
    mat.set_editor_property('used_with_instanced_static_meshes',True)
    lib=u.MaterialEditingLibrary
    node=lib.create_material_expression(mat,u.MaterialExpressionConstant3Vector,-300,0)
    node.set_editor_property('constant',u.LinearColor(.21,.245,.28,1.))
    assert lib.connect_material_property(node,'',u.MaterialProperty.MP_EMISSIVE_COLOR)
    lib.recompile_material(mat)
    assert assets.save_loaded_asset(mat,False)
lens=assets.load_asset(path) if assets.does_asset_exist(path) else old_lens
assert lens and (not check or lens!=old_lens)
cases, lenses, mounts = [], [], []
def overhead(x,y,top,hanging):
    z=top-hanging
    cases.append(u.Transform(location=V(x,y,z-6),scale=V(2.4,.52,.12)))
    for dx in (-56,56):
        lenses.append(u.Transform(location=V(x+dx,y,z-13),scale=V(1.05,.36,.025)))
    if hanging:
        for dx in (-96,96):
            mounts.append(u.Transform(location=V(x+dx,y,z+hanging/2),scale=V(.06,.06,hanging/100)))
for side in (-1,1):
    for x in (-70900,-69300):
        for y in (1200,2200):overhead(x,side*y,20428,340)
    for x in (-71700,-70100,-68500):overhead(x,side*2380,20428,360)
    for x in (57500,60700,64000):overhead(x,side*12020,shops['floor']+334,0)
specs=((steel,panels,True),(trim,rails,False),(edge,caps,False),
       (trim,cases,False),(lens,lenses,False),(edge,mounts,False))
for material,ts,solid in specs:
    matches=[]
    for g in groups:
        if get(g,'mesh')!=cube or list(get(g,'materials')) not in ([[material],[old_lens]] if material==lens and not check else [[material]]):continue
        prev=list(get(g,'transforms'))
        if len(prev)==len(ts) and (prev[0].translation-ts[0].translation).length()<.1:
            matches.append(g)
    assert len(matches)<=1
    if check:
        assert len(matches)==1 and get(matches[0],'walk_collision')==solid
        for a,b in zip(get(matches[0],'transforms'),ts):
            assert (a.translation-b.translation).length()<.1 and (a.scale3d-b.scale3d).length()<.001
    for g in matches:groups.remove(g)

# Compare transformed bounds in ship coordinates against furnishings and fixed walls.
hits=[]
def inspect(mesh,t,label,parent=None):
    if not mesh:return
    b=mesh.get_bounds()
    c=t.transform_location(b.origin)
    if parent:c=parent.transform_location(c)
    half=b.box_extent*t.scale3d
    limit=half.length()
    near=[r for r in records if abs(c.x-r['center_cm'][0])<limit+11 and abs(c.y-r['center_cm'][1])<limit+280 and abs(c.z-r['center_cm'][2])<limit+130]
    if not near:return
    vs=[t.transform_location(b.origin+b.box_extent*V(i,j,k)) for i in (-1,1) for j in (-1,1) for k in (-1,1)]
    if parent:vs=[parent.transform_location(v) for v in vs]
    lo,hi=[[fn(getattr(v,a) for v in vs) for a in 'xyz'] for fn in (min,max)]
    for r in near:
        if all(lo[i]<x+d/2-1 and hi[i]>x-d/2+1 for i,(x,d) in enumerate(zip(r['center_cm'],r['size_cm']))):
            hits.append((r['room'],r['center_cm'][:2],label,mesh.get_name(),list(map(round,lo)),list(map(round,hi))))
for g in groups:
    if get(g,'hidden'):continue
    m=get(g,'mesh')
    for t in get(g,'transforms'):
        if abs(t.translation.x)>48000 or abs(t.scale3d.x)>100:inspect(m,t,'structure')
rooms_checked=0
batches=[get(layout,'officer_quarters')]
batches.extend(get(get(ref,'asset'),'rooms') for ref in get(layout,'interior_sections'))
for rooms in batches:
    for room in rooms:
        t=get(room,'transform')
        if not (abs(t.translation.z-19700)<2 or abs(t.translation.z+2034)<2):continue
        if abs(t.translation.z+2034)<2 and any(abs(t.translation.x-r['door'][0]*100)<1 and abs(t.translation.y-r['door'][1]*100)<1 for r in shops['rooms']):rooms_checked+=1
        fs=get(room,'furnishings') or get(u.get_default_object(get(room,'room_class')),'furnishings')
        for f in fs:inspect(get(f,'mesh'),get(f,'transform'),'equipment',t)
u.log('PARTITIONS hits='+str(len(hits))+' '+str(hits[:5]))
assert not hits and rooms_checked==6,rooms_checked
for mat,ts,solid in specs:
    group=u.OrionLaunchMeshGroup()
    group.set_editor_properties(dict(mesh=cube,materials=[mat],transforms=ts,walk_collision=solid))
    groups.append(group)
# Narrow the flanking light pools while keeping the main shop aisle bright.
adjusted=0
for f in lights:
    v=get(f,'position')
    if not get(f,'alert_light') and abs(v.z-20050)<1 and v.x in (-70900,-69300) and abs(v.y) in (1200,2200):
        if check:assert get(f,'intensity')==5400
        f.set_editor_property('intensity',5400)
    if get(f,'alert_light') or abs(v.z+1758)>2 or abs(abs(v.y)-12700)>2:continue
    if any(abs(abs(v.x-x)-704)<2 for x in (57500,60700,64000)):
        if check:assert get(f,'intensity')==9800 and get(f,'radius')==660
        f.set_editor_properties(dict(intensity=9800,radius=660))
        adjusted+=1
u.log(f'PARTITIONS ceiling={len(cases)} rooms={rooms_checked} total={len(records)} flank_lights={adjusted}')
assert adjusted==12
report=plans/'OrionRoomLights.json'
audit=json.loads(report.read_text(encoding='utf8'))
for r in shops['rooms']:
    for lamp in audit[r['code']]['fixtures']:
        if abs(lamp['position_cm'][0]-r['door'][0]*100)>700:
            lamp.update(lumens=9800.,radius_cm=660.)
if save:
    layout.set_editor_properties(dict(mesh_groups=groups,lights=lights))
    assert u.EditorAssetLibrary.save_loaded_asset(layout,False)
    report.write_text(json.dumps(audit,indent=2,ensure_ascii=False)+'\n',encoding='utf8')
    (plans/'OrionWatchPartitions.json').write_text(json.dumps(records,indent=2)+'\n')
if check:assert json.loads((plans/'OrionWatchPartitions.json').read_text())==records

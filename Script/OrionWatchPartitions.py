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
watch_bands = []
def panel(deck, room, x,y,z,length,h,along_x=False):
    records.append(dict(deck=deck,room=room,center_cm=[x,y,z+h/2],size_cm=[length,18,h] if along_x else [18,length,h]))
    def box(dst,dx,dy,dz,w,l,height):
        if along_x:dx,dy,w,l=dy,dx,l,w
        dst.append(u.Transform(location=V(x+dx,y+dy,z+dz),scale=V(w/100,l/100,height/100)))
    box(panels,0,0,h/2,18,length,h)
    for dz,height in ((10,20),(112,10),(h-7,14)):
        # Keep kick plates, lintels and overhead trim dark. No extra light actors.
        dest=watch_bands if deck==2 and h>=112+height/2 and dz==112 else rails
        box(dest,0,0,min(dz,h-5),19,length-8,height)
    for side in (-1,1):
        box(caps,0,side*(length/2-2),h/2,20,4,h)
# Open cross-passage to both stair approaches, between the two banks.
# Each watch room has its own inward-facing 3 m bulkhead opening.
for side in (-1,1):
    for outer,jamb in ((-71900,-70300),(-68300,-69900)):
        mid=(outer+jamb)/2
        for y in (600,1650,3120):
            panel(2,'Aft watch',mid,side*y,19700,1582,284,True)
        panel(2,'Aft watch',outer,side*1860,19700,2538,284)
        for lo,hi in ((591,950),(1250,2250),(2550,3129)):
            panel(2,'Aft watch',jamb,side*(lo+hi)/2,19700,hi-lo,284)
        for y in (1100,2400):
            panel(2,'Aft watch lintel',jamb,side*y,19940,300,44)
shops=json.loads((plans/'OrionDeckPackPlacement.json').read_text())['13']
for r in shops['rooms']:
    x,y=r['door']
    for offset in (-430,430):
        panel(13,r['code'],x*100+offset,y*100+r['side']*500,shops['floor'],360,248)
assert len(panels)==48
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
assert len(watch_bands)==28 and len(rails)==116
band_name='M_OrionWatchBandViolet'
band_path=folder+'/'+band_name
band=assets.load_asset(band_path) if assets.does_asset_exist(band_path) else None
if not band and save:
    band=u.AssetToolsHelpers.get_asset_tools().create_asset(band_name,folder,u.Material,u.MaterialFactoryNew())
    band.set_editor_property('used_with_instanced_static_meshes',True)
    # Lit enamel with 10% of the Deck 1/2 wayfinding emission in linear space.
    color=tuple(.075*(v/255.)**2.2 for v in (170,133,218))
    lib=u.MaterialEditingLibrary
    prop=u.MaterialProperty
    for i,(out,value) in enumerate(((prop.MP_BASE_COLOR,(.029,.023,.047)),
                                    (prop.MP_ROUGHNESS,.55),(prop.MP_EMISSIVE_COLOR,color))):
        rgb=isinstance(value,tuple)
        node=lib.create_material_expression(band,u.MaterialExpressionConstant3Vector if rgb else u.MaterialExpressionConstant,-300,i*180)
        if rgb:node.set_editor_property('constant',u.LinearColor(*value,1.))
        else:node.set_editor_property('r',value)
        assert lib.connect_material_property(node,'',out)
    lib.recompile_material(band)
    assert assets.save_loaded_asset(band,False)
if check or save:
    assert band and get(band,'used_with_instanced_static_meshes')
    node=u.MaterialEditingLibrary.get_material_property_input_node(band,u.MaterialProperty.MP_EMISSIVE_COLOR)
    c=get(node,'constant')
    assert 0<c.g<c.r<c.b<.06
specs=((steel,panels,True),(trim,rails,False),(edge,caps,False),(band,watch_bands,False),
       (trim,cases,False),(lens,lenses,False),(edge,mounts,False))
for material,ts,solid in specs:
    # Old layouts started with the short screen at the port watch desk.
    counts={len(ts)}
    if not check and (ts is panels or ts is rails or ts is caps):
        stride=3 if ts is rails else len(ts)//len(panels)
        counts.update(n*stride for n in (18,38))
        if ts is rails:counts.add(len(panels)*3)  # Earlier layout grouped all trim together.
    matches=[]
    for g in groups:
        if get(g,'mesh')!=cube or list(get(g,'materials')) not in ([[material],[old_lens]] if material==lens and not check else [[material]]):continue
        prev=list(get(g,'transforms'))
        if len(prev) in counts and ((prev[0].translation-ts[0].translation).length()<.1 or
                (not check and len(prev)!=len(ts) and abs(prev[0].translation.x+71480)<1)):
            matches.append(g)
    assert len(matches)<=1
    if check:
        assert len(matches)==1 and get(matches[0],'walk_collision')==solid
        assert len(get(matches[0],"transforms"))==len(ts)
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
watch_checked=0
batches=[get(layout,'officer_quarters')]
batches.extend(get(get(ref,'asset'),'rooms') for ref in get(layout,'interior_sections'))
for rooms in batches:
    for room in rooms:
        t=get(room,'transform')
        if check and any((t.translation-V(x,side*y,z)).length()<1
                         for side in (-1,1) for x,y,z in
                         ((-70900,2200,19700),(-69300,2200,19700),(2200,1100,14545),(5600,1100,14545))):
            items=get(room,'furnishings')
            assert items and not any(get(f,'mesh').get_name()=='SM_OrionServiceRack' for f in items)
            watch_checked+=1
        if not (abs(t.translation.z-19700)<2 or abs(t.translation.z+2034)<2):continue
        if abs(t.translation.z+2034)<2 and any(abs(t.translation.x-r['door'][0]*100)<1 and abs(t.translation.y-r['door'][1]*100)<1 for r in shops['rooms']):rooms_checked+=1
        fs=get(room,'furnishings') or get(u.get_default_object(get(room,'room_class')),'furnishings')
        for f in fs:inspect(get(f,'mesh'),get(f,'transform'),'equipment',t)
u.log('PARTITIONS hits='+str(len(hits))+' '+str(hits[:5]))
assert not hits and rooms_checked==6,rooms_checked
for mat,ts,solid in specs:
    if not mat:continue
    group=u.OrionLaunchMeshGroup()
    group.set_editor_properties(dict(mesh=cube,materials=[mat],transforms=ts,walk_collision=solid))
    groups.append(group)
u.log(f'PARTITIONS ceiling={len(cases)} rooms={rooms_checked} total={len(records)}')
# Light the public stair approaches without affecting the bridge or flight deck.
for x in range(-71700,-67499,300):
    for side in (-1,1):
        at=V(x,side*440,19972)
        old=[f for f in lights if (get(f,'position')-at).length()<.1]
        if check:assert len(old)==1 and get(old[0],'intensity')==679
        if not old:
            lamp=u.OrionLaunchLight()
            lamp.set_editor_properties(dict(position=at,intensity=679,radius=1000))
            lights.append(lamp)
if save:
    layout.set_editor_property('lights',lights)
    layout.set_editor_property("mesh_groups",groups)
    assert u.EditorAssetLibrary.save_loaded_asset(layout,False)
    (plans/'OrionWatchPartitions.json').write_text(json.dumps(records,indent=2)+'\n')
if check:assert watch_checked==8,watch_checked
if check:assert json.loads((plans/'OrionWatchPartitions.json').read_text())==records

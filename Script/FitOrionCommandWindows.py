"""Fit the D01 and D02 window banks and mark a continuous 300 cm bridge perimeter."""
import unreal as u, json, math
from pathlib import Path
root=Path(u.Paths.project_dir())
folder=root/'ArtSource/Assets/Orion/Windows'
dest='/Game/Models/Orion/Windows'
name='OrionHullCommandWindows'
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
apply='-FitCommandWindows' in u.SystemLibrary.get_command_line().split()
if apply and (not assets.does_asset_exist(dest+'/'+name) or '-RefreshHull' in u.SystemLibrary.get_command_line().split()):
    opt=u.FbxImportUI()
    opt.set_editor_properties(dict(import_mesh=True,import_as_skeletal=False,import_textures=False,import_materials=False,automated_import_should_detect_type=False,mesh_type_to_import=u.FBXImportType.FBXIT_STATIC_MESH))
    opt.static_mesh_import_data.set_editor_properties(dict(combine_meshes=True,auto_generate_collision=False))
    task=u.AssetImportTask()
    task.set_editor_properties(dict(filename=str(folder/(name+'.fbx')),destination_path=dest,destination_name=name,options=opt,automated=True,save=True,replace_existing=True,replace_existing_settings=True))
    u.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
mesh=assets.load_asset(dest+'/'+name)
old=assets.load_asset(dest+'/OrionHullTwoDorsalWindows')
get=lambda o,k:o.get_editor_property(k)
V=u.Vector
assert mesh and (mesh.get_bounds().box_extent-old.get_bounds().box_extent).length()<2
assert (mesh.get_bounds().origin-old.get_bounds().origin).length()<2
assert len(get(mesh,'static_materials'))==len(get(old,'static_materials'))
layout=assets.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
groups=list(get(layout,'mesh_groups'))
hull,=[g for g in groups if get(g,'mesh') in (old,mesh)]
if apply:
    for j,slot in enumerate(get(old,'static_materials')):
        mesh.set_material(j,get(slot,'material_interface'))
    assert assets.save_loaded_asset(mesh,False)
    hull.set_editor_property('mesh',mesh)
assert get(hull,'mesh')==mesh
cube=assets.load_asset('/Engine/BasicShapes/Cube')
panes=json.loads((folder/'command_windows.json').read_text())
seen=set()
guards=0
for g in groups:
    if get(g,'mesh')!=cube:continue
    ts=list(get(g,'transforms'))
    changed=False
    for t in ts:
        v=t.translation
        if abs(v.x-4847.5)<1 and abs(abs(v.y)-3915)<1 and abs(t.scale3d.x-68.95)<.1 and 16560<v.z<16621:
            if apply:
                t.translation=V(v.x,v.y,16580)
                t.scale3d=V(t.scale3d.x,t.scale3d.y,.40)
                changed=True
            assert abs(t.scale3d.z-.4)<.01
            guards+=1
        if abs(v.x-4847.5)<1 and abs(abs(v.y)-3420)<1 and abs(t.scale3d.x-68.95)<.1 and 17360<v.z<17421:
            if apply:
                t.translation=V(v.x,v.y,17380)
                t.scale3d=V(t.scale3d.x,t.scale3d.y,.40)
                changed=True
            assert abs(t.scale3d.z-.4)<.01
            guards+=1
        if v.x>0 and abs(t.scale3d.x-7.84)<.01 and abs(t.scale3d.y-.28)<.01:
            if abs(v.z-17120.85)<1 or abs(v.z-17768.4)<1:
                if apply:
                    t.translation=V(v.x,v.y,17320 if v.z<17360 else 17885)
                    changed=True
        for i,r in enumerate(panes):
            if abs(v.x-100*r['x'])>1 or r['side']*v.y<3000:continue
            if abs(t.scale3d.x-(7.824 if v.x<0 else 11.224))>.02 and abs(t.scale3d.x-r['width']-.024)>.02:continue
            if abs(v.z-50*(r['low']+r['high']))>170:continue
            assert i not in seen
            seen.add(i)
            height=(r['high']-r['low']+.024)*math.hypot(1,r['slopeYPerZ'])
            target=V(r['x']*100,r['interiorY']*100,50*(r['low']+r['high']))
            if apply:
                t.translation=target
                t.scale3d=V(r['width']+.024,t.scale3d.y,height)
                changed=True
            assert abs(t.scale3d.x-r["width"]-.024)<.01 and (t.translation-target).length()<.2 and abs(t.scale3d.z-height)<.01
    if changed:g.set_editor_property('transforms',ts)
assert guards==4 and len(seen)==28,(guards,seen)
# Flush deck markings around the central consoles. Leave the staircase outside.
trim=assets.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
lines=[]
for offset in (-153,153):
    half=3200+offset
    left,right=1750-offset,7970+offset
    for s in (-1,1):
        lines.append(u.Transform(location=V((left+right)/2,s*half,16560.6),scale=V((right-left)/100,.06,.006)))
    for x in (left,right):
        lines.append(u.Transform(location=V(x,0,16560.6),scale=V(.06,(2*half-6)/100,.006)))
marks=[g for g in groups if get(g,'mesh')==cube and len(get(g,'transforms'))==8 and (get(g,'transforms')[0].translation-lines[0].translation).length()<1]
if not marks and apply:
    g=u.OrionLaunchMeshGroup()
    g.set_editor_properties(dict(mesh=cube,transforms=lines,materials=[trim],walk_collision=False,chase_row=-1))
    groups.append(g)
else:assert len(marks)==1
# Keep the glass side unobstructed and recess all feet inside the lane stripe.
rails,posts=[],[]
def segment(x,y,span,along_y=False):
    def part(dst,offset,z,w,d,h):
        a,b=(y,x) if along_y else (x,y)
        location=V(b,a+offset,16560+z) if along_y else V(a+offset,b,16560+z)
        scale=V(d,w,h) if along_y else V(w,d,h)
        dst.append(u.Transform(location=location,scale=scale/100))
    part(rails,0,101,span,8,7)
    part(posts,0,52,span,4,4)
    bays=math.ceil(span/200)
    for i in range(bays+1):
        at=(i/bays-.5)*(span-14)
        part(posts,at,50,6,6,100)
        part(posts,at,2,14,16,4)
for side in (-1,1):
    for x in (2400,3600,4800,6000,7200):
        segment(x,side*3025,832)
    for y in (650,1850):
        segment(1925,side*y,810,True)
    # Short returns stop before the console row and the stairs.
    segment(7795,side*2490,780,True)
# Retain the full-height safety guard around the gallery void. Cap it with
# blue rails and brushed stanchions on the inside, away from the windows.
for side in (-1,1):
    for x,y,dx,dy,count in ((4850,side*2400,5100,21,26),(4850+side*2550,0,21,4800,24)):
        rails.append(u.Transform(location=V(x,y,17487),scale=V(dx,dy,5)/100))
        for i in range(count):
            t=(i+.5)/count-.5
            posts.append(u.Transform(location=V(x+t*dx if dx>dy else x,y+t*dy if dy>dx else y,17422),scale=V(9,21,124)/100 if dx>dy else V(21,9,124)/100))
for ts,path in [(rails,'/Game/ThirdPerson/OrionWayfinding/Circulation/M_OrionDeckBandBlue'),
                (posts,'/Game/Models/Orion/Corridors/M_OrionCeilingPipe_BrushedSteel')]:
    mat=assets.load_asset(path)
    assert mat
    match=[g for g in groups if get(g,'mesh')==cube and get(g,'transforms') and
           (get(g,'transforms')[0].translation-ts[0].translation).length()<1]
    if apply:
        for g in match:groups.remove(g)
        g=u.OrionLaunchMeshGroup()
        g.set_editor_properties(dict(mesh=cube,transforms=ts,materials=[mat],walk_collision=True,chase_row=-1))
        groups.append(g)
    else:assert len(match)==1 and len(get(match[0],'transforms'))==len(ts)
# Short throw lights below the high ceiling keep the glazed perimeter legible.
lights=list(get(layout,'lights'))
positions=[(x,side*y,z) for side in (-1,1) for x in range(1850,7900,600)
           for y,z in ((3130,16796),(3140,17596))]
positions.extend((x,y,16796) for x in (1750,7970) for y in range(-2600,2601,650))
positions.extend((x,side*y,19980) for side in (-1,1) for x in range(-71400,-68300,600) for y in (4700,5500))
for xyz in positions:
    at=V(*xyz)
    existing=[f for f in lights if (get(f,'position')-at).length()<.1]
    if apply:
        assert len(existing)<=1
        lamp=existing[0] if existing else u.OrionLaunchLight()
        lamp.set_editor_properties(dict(position=at,intensity=3200,radius=910))
        if not existing:lights.append(lamp)
    else:assert len(existing)==1 and get(existing[0],'intensity')==3200
if apply:
    layout.set_editor_properties(dict(mesh_groups=groups,lights=lights))
    assert assets.save_loaded_asset(layout,False)
u.log(f'HEAD_CHECK fitted windows={len(seen)} lowered sills={guards} perimeter_cm=300')

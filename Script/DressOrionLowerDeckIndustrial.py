"""Place Lower Decks 12–14 maintenance, ordnance and parts inventory meshes."""
import json
from collections import defaultdict
from pathlib import Path
import sys
import unreal as u

root=Path(u.Paths.project_dir())

levels=u.get_editor_subsystem(u.LevelEditorSubsystem)
editor=u.get_editor_subsystem(u.EditorActorSubsystem)
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
tools=u.AssetToolsHelpers.get_asset_tools()
target="/Game/Models/Orion/Equipment/LowerDeckIndustrial"
props={}
for kind in ("PartsCase","CargoCrate","ServicePump"):
    name="SM_Orion"+kind
    path=f"{target}/{name}"
    if not assets.does_asset_exist(path):
        task=u.AssetImportTask()
        task.filename=str(root/"ArtSource/GameFBX/OrionEquipment/LowerDeckIndustrial"/(name+".fbx"))
        task.destination_path=target
        task.destination_name=name
        task.automated=True
        task.save=True
        options=u.FbxImportUI()
        options.set_editor_property("import_mesh",True)
        options.set_editor_property("import_as_skeletal",False)
        options.set_editor_property("import_materials",True)
        options.set_editor_property("import_textures",False)
        options.static_mesh_import_data.set_editor_property("auto_generate_collision",True)
        task.options=options
        tools.import_asset_tasks([task])
    props[kind]=assets.load_asset(path)
props["OrdnanceRack"]=assets.load_asset("/Game/Models/Orion/Equipment/Ordnance/SM_OrionMissileHandlingRack")
assert all(isinstance(mesh,u.StaticMesh) for mesh in props.values())

assert levels.load_level("/Game/ThirdPerson/Maps/OrionCentralCoreReview")
scene=editor.get_all_level_actors()
data=json.loads((root/"ArtSource/Assets/Orion/Wayfinding/DeckPlans/OrionDeckPackPlacement.json").read_text())
region="Orion lower deck industrial fitout"
floors={"12":-654.1747139,"13":-2034.1747139,"14":-5500.0}
layout=assets.load_asset("/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay")
sys.path.insert(0,str(root/"Script"))
from InstallOrionLowerDeckRoomShells import add_missing_lower_rooms
new_placements=add_missing_lower_rooms(layout,scene,data,floors)
scene=editor.get_all_level_actors()
def intersects(a,b):
    return a[0]<b[2] and a[2]>b[0] and a[1]<b[3] and a[3]>b[1]

obstacles={deck:[] for deck in floors}
for actor in scene:
    if str(actor.get_folder_path()).startswith(region):
        continue
    components=actor.get_components_by_class(u.StaticMeshComponent)
    for c in components:
        if not c.static_mesh or c.static_mesh in props.values():
            continue
        bounds=c.static_mesh.get_bounding_box()
        if isinstance(c,u.InstancedStaticMeshComponent):
            if not isinstance(actor,u.OrionOfficerQuarters):
                continue
            transforms=[c.get_instance_transform(i,True) for i in range(c.get_instance_count())]
        else:
            transforms=[c.get_world_transform()]
        for t in transforms:
            corners=[t.transform_location(u.Vector(x,y,z)) for x in (bounds.min.x,bounds.max.x)
                     for y in (bounds.min.y,bounds.max.y) for z in (bounds.min.z,bounds.max.z)]
            low_z=min(p.z for p in corners)
            high_z=max(p.z for p in corners)
            footprint=(min(p.x for p in corners),min(p.y for p in corners),
                       max(p.x for p in corners),max(p.y for p in corners))
            # Structural shell bounds span voids and whole decks. The room
            # plan supplies those boundaries; only local props are obstacles.
            if footprint[2]-footprint[0]>750 or footprint[3]-footprint[1]>750:
                continue
            for deck,z in floors.items():
                if high_z>z+7 and low_z<z+180:
                    obstacles[deck].append(footprint)

plans=[]
for deck,z in floors.items():
    for room in data[deck]["rooms"]:
        title=room["name"].lower()
        if not any(k in title for k in ("shop","power","maintenance","plant","store","spares","cargo","laundry","uniform")):
            continue
        x0,y0,x1,y1=(v*100 for v in room["bounds"])
        door_x,door_y=(v*100 for v in room["door"])
        side=room["side"]
        if "launch support shop" in title:
            sequence=["OrdnanceRack","ServicePump","PartsCase","CargoCrate","CargoCrate"]
        elif any(k in title for k in ("shop","plant","power","maintenance","laundry")):
            sequence=["ServicePump","ServicePump","CargoCrate","PartsCase","PartsCase"]
        else:
            sequence=["CargoCrate","CargoCrate","CargoCrate","PartsCase","PartsCase"]
        depth=(max(y1,y0)-min(y1,y0))
        keep_clear=(door_x-120,y0,door_x+120,y1)
        room_bounds=(x0,y0,x1,y1)
        occupied=[rect for rect in obstacles[deck] if intersects(rect,room_bounds)]
        placed=[]
        for kind in sequence:
            mesh=props[kind]
            b=mesh.get_bounding_box()
            found=None
            # Rear-wall placement with a clear central door-to-wall service aisle.
            for behind in (155,275,395):
                if behind>=depth-180: continue
                py=(y1-behind) if side>0 else (y0+behind)
                for px in range(round(x0+200),round(x1-190),105):
                    margin=24
                    sign=1 if side>0 else -1
                    xx=(px+sign*b.min.x,px+sign*b.max.x)
                    yy=(py+sign*b.min.y,py+sign*b.max.y)
                    rect=(min(xx)-margin,min(yy)-margin,max(xx)+margin,max(yy)+margin)
                    if rect[0]<=x0+12 or rect[1]<=y0+12 or rect[2]>=x1-12 or rect[3]>=y1-12:
                        continue
                    if intersects(rect,keep_clear) or any(intersects(rect,p) for p in occupied):
                        continue
                    found=(px,py,rect)
                    break
                if found: break
            if found:
                px,py,footprint=found
                occupied.append(footprint)
                placed.append((kind,px,py))
        assert placed,room["code"]
        for number,(kind,px,py) in enumerate(placed,1):
            plans.append((deck,room["code"],kind,number,px,py,z,side))
        u.log(f"ORION_LOWER_DRESS_PLAN {room['code']} {room['name']} placed={len(placed)}/{len(sequence)}")
rooms={a.get_actor_label():a for a in scene if isinstance(a,u.OrionOfficerQuarters)}
by_room=defaultdict(list)
for _,code,kind,_,x,y,z,side in plans:
    actor=rooms[code+" furnishings"]
    world=u.Transform(location=u.Vector(x,y,z),rotation=u.Rotator(yaw=0 if side>0 else 180))
    prop=u.OrionQuarterProp()
    prop.set_editor_property("mesh",props[kind])
    prop.set_editor_property("transform",u.MathLibrary.make_relative_transform(world,actor.get_actor_transform()))
    prop.set_editor_property("collision",True)
    by_room[actor].append(prop)

sections=[]
for ref in layout.get_editor_property("interior_sections"):
    cell=ref.get_editor_property("cell")
    suffix="_".join(("N" if n<0 else "P")+str(abs(n)) for n in (cell.x,cell.y,cell.z))
    obj=assets.load_asset("/Game/Models/Orion/LaunchBay/InteriorSections/DA_OrionRooms_"+suffix)
    assert isinstance(obj,u.OrionRoomSection),ref
    sections.append((obj,"rooms",list(obj.get_editor_property("rooms"))))
sections.append((layout,"officer_quarters",list(layout.get_editor_property("officer_quarters"))))
if new_placements:
    sections[-1][2].extend(new_placements)
changed=set()
for actor, additions in by_room.items():
    anchor=actor.get_actor_location()
    matches=[(i,j,p) for i,(_,_,placements) in enumerate(sections) for j,p in enumerate(placements)
             if p.get_editor_property("room_class")==actor.get_class()
             and (p.get_editor_property("transform").translation-anchor).length()<.4]
    assert matches,actor.get_actor_label()
    index,_,placement=matches[0]
    # Older live data retained a fixed placement when this same room was
    # moved into a streamed section. Keep the streamed copy where available.
    for duplicate_section,duplicate_index,duplicate in reversed(matches[1:]):
        assert (duplicate.get_editor_property("transform").rotation
                ==placement.get_editor_property("transform").rotation),actor.get_actor_label()
        sections[duplicate_section][2].pop(duplicate_index)
        changed.add(duplicate_section)
        u.log(f"ORION_LOWER_DUPLICATE_REMOVED {actor.get_actor_label()}")
    existing=[p for p in actor.get_editor_property("furnishings")
              if p.get_editor_property("mesh") not in props.values()]
    placement.set_editor_property("furnishings",existing+additions)
    changed.add(index)
for i in changed:
    obj,key,placements=sections[i]
    obj.set_editor_property(key,placements)
    assert assets.save_loaded_asset(obj,False),obj.get_path_name()
for actor, additions in by_room.items():
    existing=[p for p in actor.get_editor_property("furnishings")
              if p.get_editor_property("mesh") not in props.values()]
    actor.set_editor_property("furnishings",existing+additions)
assert levels.save_current_level()
u.log(f"ORION_LOWER_DECK_DRESS_BAKED {len(plans)} props")

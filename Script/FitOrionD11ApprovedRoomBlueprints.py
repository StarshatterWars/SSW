"""Fit editable furnishing Blueprints to the approved Deck 11 room shells."""
from pathlib import Path
import json
import sys

import unreal

root = Path(unreal.Paths.project_dir())
sys.path.insert(0, str(root / 'Script'))
from ExportOrionLaunchLayout import export_layout
from FurnishOrionDeck11Branches import fitted_prop, DESK, CHAIR, BED, CABINET, CRATE, LIVING, OPS

assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
tools = unreal.AssetToolsHelpers.get_asset_tools()
destination = '/Game/Models/Orion/Quarters'
folder = 'Orion Deck 11 approved room furnishings'
floor = -234.1747139
table = LIVING+'FurnitureMeshes/SM_Table_B'
sofa = LIVING+'FurnitureMeshes/SM_Sofa_LoveSeat_V008'
rack = OPS+'IndustrProps/SM_CargoRack'

def desks(paired):
    return [(DESK,x,y,140,70,80,180) for x,y in paired] + [
        (CHAIR,x,y+87,53,55,95,0) for x,y in paired]

def tables(rows):
    return [(table,x,y,145,76,78,0) for x,y in rows] + [
        (CHAIR,x+offset,y+92*side,52,55,95,0 if side>0 else 180)
        for x,y in rows for offset in (-34,34) for side in (-1,1)]

def storage(mesh, size):
    return [(mesh,x,y,*size,0) for x in (-270,270) for y in (250,750)]

definitions = {
    'Briefing': tables([(-248,250),(248,750)]),
    'Planning': tables([(-248,750)])+desks([(248,250)]),
    'Crew admin': desks([(-250,250),(250,250)])+[(CABINET,255,750,120,60,170,180)],
    'Training': desks([(x,y) for x in (-250,250) for y in (240,700)]),
    'Duty offices': desks([(-250,250),(250,700)]),
    'Records': storage(CABINET,(100,62,183)),
    'Crew dayrooms': [(sofa,x,y,145,72,91,180 if y>500 else 0)
                       for x,y in ((-255,220),(255,780))]
                     +[(table,-255,340,110,64,50,0),(table,255,660,110,64,50,0)],
    'Quiet rooms': [(sofa,x,y,145,72,91,180 if y>500 else 0)
                    for x,y in ((-255,240),(255,750))],
    'Service stores': storage(rack,(140,70,200)),
    'Maintenance': desks([(-250,250)])+[(rack,255,750,140,70,200,180),(CRATE,255,250,85,68,76,0)],
    'Mess section': tables([(x,y) for x in (-248,248) for y in (235,765)]),
    'Medical triage': [(BED,x,y,108,205,116,90) for x,y in ((-255,250),(255,750))]
                      +[(CABINET,-255,750,120,60,170,180)],
}
definitions['Crew support'] = desks([(-250,235),(250,750)])
definitions['Crew services'] = definitions['Crew support']
reuse = {'Crew support': 'CrewSupportCompact', 'Crew services': 'CrewSupportCompact'}

def blueprint(room_type):
    name = 'BP_OrionDeck11'+reuse.get(room_type, room_type.title().replace(' ', ''))
    path = f'{destination}/{name}'
    if assets.does_asset_exist(path):
        cls = unreal.load_class(None,f'{path}.{name}_C')
    else:
        factory = unreal.BlueprintFactory()
        parent = unreal.OrionOfficerQuarters
        if room_type in reuse:
            parent = unreal.load_class(None, f'{destination}/BP_OrionDeck11CrewSupport.BP_OrionDeck11CrewSupport_C')
        factory.set_editor_property('parent_class', parent)
        bp = tools.create_asset(name,destination,unreal.Blueprint,factory)
        assert bp, name
        unreal.BlueprintEditorLibrary.compile_blueprint(bp)
        cls = bp.generated_class()
        defaults = unreal.get_default_object(cls)
        defaults.modify()
        defaults.set_editor_property('has_monitor',False)
        defaults.set_editor_property('furnishings',[
            fitted_prop(mesh,x,y,0,dx,dy,dz,yaw)
            for mesh,x,y,dx,dy,dz,yaw in definitions[room_type]])
        assert assets.save_loaded_asset(bp,False)
    assert cls and unreal.get_default_object(cls).get_editor_property('furnishings'), name
    return cls

assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start, = (a.get_actor_transform() for a in actors.get_all_level_actors() if isinstance(a,unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
scene = actors.get_all_level_actors()
data = json.loads((root/'ArtSource/Assets/Orion/Wayfinding/DeckPlans/OrionD11ApprovedRooms.json').read_text())
classes = {name:blueprint(name) for name in sorted({row['name'] for row in data})}
prepared = []
for row in data:
    name, frame = row['name'], row['frame']
    x0,x1,y0,y1 = (value*100 for value in row['bounds_m'])
    if frame == 8:
        y0,y1 = max(y0,-1784),min(y1,1784)
    x,y = (x0+x1)/2,(y0+y1)/2
    side = row['side'][0].upper()
    sign = f'D11-F{frame:02d}-{side} {name}'
    door_x,door_y = (value*100 for value in row['door_m'])
    matching = [a for a in scene if a.get_actor_label()==sign+' / sliding door'
                and abs(a.get_actor_location().x-door_x)<80 and abs(a.get_actor_location().y-door_y)<180]
    assert len(matching)==1, sign
    entry = matching[0].get_actor_location()
    if frame == 8:
        y = entry.y
    elif frame == 7:
        y += 120 if side=='S' else -120
    room_class = classes[name]
    props = unreal.get_default_object(room_class).get_editor_property('furnishings')
    yaw = 0 if side=='S' else 180
    # Templates use a front-to-back span of 1,000 cm around local Y=500.
    location = unreal.Vector(x,y-500 if side=='S' else y+500,floor)
    transform = unreal.Transform(location=location,rotation=unreal.Rotator(yaw=yaw))
    for prop in props:
        mesh, relative = prop.get_editor_property('mesh'),prop.get_editor_property('transform')
        center, extent = mesh.get_bounds().origin,mesh.get_bounds().box_extent
        points = [transform.transform_location(relative.transform_location(center+unreal.Vector(sx*extent.x,sy*extent.y,0)))
                  for sx in (-1,1) for sy in (-1,1)]
        assert all(x0+22<p.x<x1-22 and y0+22<p.y<y1-22 for p in points),(sign,mesh.get_name())
        # Keep both the frame-door approach and the main-spine door approach clear.
        assert (max(p.x for p in points)<x-102 or min(p.x for p in points)>x+102)             and (max(p.y for p in points)<y-85 or min(p.y for p in points)>y+85),(sign,mesh.get_name())
        entry_axis = 'y' if frame else 'x'
        along_entry = [getattr(p,entry_axis) for p in points]
        entry_midpoint = getattr(entry,entry_axis)
        assert max(along_entry)<entry_midpoint-60 or min(along_entry)>entry_midpoint+60,(sign,mesh.get_name())
    prepared.append((sign,room_class,location,yaw))

for a in scene:
    if str(a.get_folder_path())==folder:
        assert actors.destroy_actor(a)
for sign,room_class,location,yaw in prepared:
    instance = actors.spawn_actor_from_class(room_class,location,unreal.Rotator(yaw=yaw))
    assert instance
    instance.set_actor_label(sign+' / furnishings')
    instance.set_folder_path(unreal.Name(folder))

assert levels.save_current_level()
export_layout(start)
layout=assets.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
classes_used=set(classes.values())
placements=[p for p in layout.get_editor_property('officer_quarters')
            if p.get_editor_property('room_class') in classes_used
            and not p.get_editor_property('unfurnished')]
for sign,room_class,location,_ in prepared:
    assert any(p.get_editor_property('room_class')==room_class
               and (p.get_editor_property('transform').translation-location).length()<1
               for p in placements),sign
unreal.log(f'ORION_D11_ROOM_BLUEPRINTS_EXPORTED rooms={len(prepared)} classes={len(classes_used)}')
unreal.SystemLibrary.quit_editor()

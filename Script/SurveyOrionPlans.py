import unreal as u,json
from pathlib import Path
root=Path(u.Paths.project_dir())
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
layout=assets.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
data=json.loads((root/'ArtSource/Assets/Orion/Wayfinding/DeckPlans/OrionDeckPackPlacement.json').read_text())
floors={'12':-654.1747139,'13':-2034.1747139,'14':-5500.}
sections=[]
for ref in layout.get_editor_property("interior_sections"):
    cell=ref.get_editor_property("cell")
    suffix="_".join(("N" if n<0 else "P")+str(abs(n)) for n in (cell.x,cell.y,cell.z))
    obj=assets.load_asset("/Game/Models/Orion/LaunchBay/InteriorSections/DA_OrionRooms_"+suffix)
    assert isinstance(obj,u.OrionRoomSection),ref
    sections.append((obj,"rooms",list(obj.get_editor_property("rooms"))))
sections.append((layout,"officer_quarters",list(layout.get_editor_property("officer_quarters"))))
rows=[]
for obj,key,placements in sections:
 for p in placements:
  t=p.get_editor_property('transform')
  v=t.translation
  if -350<v.z<5300:
   rows.append([p.get_editor_property('room_class').get_name(),round(v.x,1),round(v.y,1),round(v.z,1),round(t.rotation.rotator().yaw),obj.get_name(),[f.get_editor_property('mesh').get_path_name() for f in p.get_editor_property('furnishings') if f.get_editor_property('mesh')]])
(root/'Saved/OrionAllSurvey.json').write_text(json.dumps(rows))
doors=[]
for t in layout.get_editor_property('crew_bulkhead_doors'):
 v=t.translation
 if abs(v.z+234)<250:doors.append([round(v.x/100,2),round(v.y/100,2),round(v.z)])
(root/'Saved/Orion11Doors.json').write_text(json.dumps(doors))

panels={}
for p in layout.get_editor_property('door_panels'):
 t=p.get_editor_property('transform')
 v=t.translation
 if abs(v.z+234)<200:
  panels[str(p.get_editor_property('door_label')).split()[0]]=[round(v.x/100,2),round(v.y/100,2)]
(root/'Saved/Orion11Panels.json').write_text(json.dumps(panels))

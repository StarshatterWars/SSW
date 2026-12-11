import json
import re
from pathlib import Path
import unreal as u

root = Path(u.Paths.project_dir())
out = root / 'Saved/FleetHullFinish'
ships = json.loads((root/'Content/GameData/Ships/ships.json').read_text(encoding='utf-8-sig'))
factions = ('Terellian','Dantari','Marakan')
excluded = {'Station','Starbase','Hulk','Mine','Farcaster','Drone'}
focus = [s for s in ships if s['ShipEmpire'] in factions and s['ShipClass'] not in excluded
         and s['Category'] not in ('Structure','Debris','Station','Platform','GroundUnit')
         and s['Model'] and not s['Model'].startswith('Hulk-')]
names = sorted({s['Model'] if s['Model'] not in ('IM3500','IM4300','IM2800') else
                {'IM3500':'CargoA','IM4300':'CargoB','IM2800':'CargoC'}[s['Model']] for s in focus})
for extra in ('Berents','CargoA','CargoB','CargoC','TankerA','TankerB','Courier','Transport'):
    if extra not in names: names.append(extra)
actor_api = u.get_editor_subsystem(u.EditorActorSubsystem)
result = {}
for name in names:
    path=f'/Game/Models/{name}/BP_{name}.BP_{name}_C'
    if not u.EditorAssetLibrary.does_asset_exist(path.split('.')[0]):
        result[name] = {'missing':path}
        continue
    cls = u.load_class(None,path)
    if not cls: continue
    actor = actor_api.spawn_actor_from_class(cls, u.Vector(0,0,1000))
    if not actor: continue
    components = actor.get_components_by_class(u.StaticMeshComponent)
    hull = next((c for c in components if c.get_fname() == 'HullMesh'),None)
    if hull and hull.get_editor_property('static_mesh'):
        mesh = hull.get_editor_property('static_mesh')
        folder=out/'hulls'
        folder.mkdir(exist_ok=True)
        export=u.AssetExportTask()
        export.object=mesh
        export.filename=str(folder/(name+'.fbx'))
        export.automated=True
        export.prompt=False
        export.exporter=u.StaticMeshExporterFBX()
        assert u.Exporter.run_asset_export_task(export),name
        bindings = []
        for i,slot in enumerate(mesh.get_editor_property('static_materials')):
            mat = hull.get_material(i)
            tex = []
            base=mat
            while isinstance(base,u.MaterialInstanceConstant):
                base=base.get_editor_property('parent')
            if isinstance(base,u.Material):
                for t in u.MaterialEditingLibrary.get_used_textures(base):
                    if isinstance(t,u.Texture2D):
                        tex.append({'path':t.get_path_name(),'width':t.blueprint_get_size_x(),'height':t.blueprint_get_size_y()})
            bindings.append({'index':i,'slot':str(slot.material_slot_name),
                'material':mat.get_path_name() if mat else None,'type':mat.get_class().get_name() if mat else None,
                'textures':tex})
        result[name]={'mesh':mesh.get_path_name(),'bindings':bindings,
                      'designs':[s['Row'] for s in focus if s['Model']==name],
                      'small_craft': any(s['Model']==name and s['Category']=='Fighter' for s in focus),
                      'faction': next((s['ShipEmpire'] for s in focus if s['Model']==name), 'Terellian'),
                      'bounds':[getattr(mesh.get_bounds().box_extent, axis) for axis in 'xyz']}
    else:
        result[name]={'missing':'HullMesh'}
    actor_api.destroy_actor(actor)
(out/'audit.json').write_text(json.dumps(result,indent=2),encoding='utf-8')
u.log('FLEET_HULL_AUDIT '+str(len(result)))
u.SystemLibrary.quit_editor()

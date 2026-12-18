"""Inspect the staged UE tree pack and write a dependency manifest for the selected SimpleWind mesh."""
from pathlib import Path
import unreal as ue, json
base=Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_dir())).resolve()
staging=(base/'importer.uproject').is_file()
assert staging or (base/'StarshatterWars.uproject').is_file()
ar=ue.AssetRegistryHelpers.get_asset_registry()
ar.search_all_assets(True)
options=ue.AssetRegistryDependencyOptions(include_soft_package_references=True,include_hard_package_references=True,
    include_searchable_names=False,include_soft_management_references=False,include_hard_management_references=False)
refs=['/Game/EuropeanHornbeam/Geometry/SimpleWind/SM_EuropeanHornbeam_Forest_09']
for ref in refs:
 obj=ue.load_asset(ref)
 assert isinstance(obj,ue.StaticMesh)
 slots=[slot.get_editor_property('material_interface') for slot in obj.get_editor_property('static_materials')]
 assert slots and all(slots)
 ue.log('HORNCHECK '+str(obj.get_bounds())+' '+str([slot.get_path_name() for slot in slots]))
packages=set()
todo=refs.copy()
while todo:
 n=todo.pop()
 if n in packages:continue
 packages.add(n)
 deps=ar.get_dependencies(n,options)
 if deps:todo.extend(str(dep) for dep in deps if str(dep).startswith('/Game/'))
manifest={}
for n in sorted(packages):
 src=base/'Content'/(n[6:]+'.uasset')
 assert src.is_file(),src
 manifest[n]=src.stat().st_size
 if not staging and n.startswith('/Game/EuropeanHornbeam/'):
  obj=ue.load_asset(n)
  assert obj,n
  if isinstance(obj,ue.Texture2D):
   if obj.get_editor_property('max_texture_size')==0 or obj.get_editor_property('max_texture_size')>2048:
    obj.set_editor_property('max_texture_size',2048)
    assert ue.EditorAssetLibrary.save_loaded_asset(obj)
   assert 0<obj.get_editor_property('max_texture_size')<=2048
   ue.log('HORNTEX '+n)
(base/'Saved/HornbeamAudit.json').write_text(json.dumps(dict(meshes=refs,packages=manifest),indent=2))
ue.log('SSW Hornbeam validated %d meshes, %d packages, %d bytes'%(len(refs),len(packages),sum(manifest.values())))

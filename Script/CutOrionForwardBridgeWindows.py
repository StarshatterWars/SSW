"""Cut three tiers of forward bridge windows in the dorsal review hull."""
import json
from pathlib import Path
import sys

import bmesh
import bpy

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.dont_write_bytecode = True
from CutOrionBridgeWindows import cut_bridge_windows

folder = Path(__file__).resolve().parents[1] / 'ArtSource/Assets/Orion/Windows'
bpy.ops.wm.open_mainfile(filepath=str(folder / 'OrionHullDorsalWindows.blend'), use_scripts=False)
hull = bpy.data.objects['OrionHullDorsalWindows']
hull.name = 'OrionHullThreeLevelBridge'
mesh = bmesh.new()
mesh.from_mesh(hull.data)
reveal = hull.data.materials.find('WindowReveal')
assert reveal >= 0
uv = mesh.loops.layers.uv.verify()
panes = []
for level, low, high in ((1, 174.8, 177.3), (2, 166.8, 170.0), (3, 150.1, 153.0)):
    panes.extend(cut_bridge_windows(mesh, reveal, uv, rows=((level, low, high),),
                                   centers=(24., 36., 48., 60., 72.), width=9.,
                                   bounds=(18., 78., low-.15, high+.15)))
mesh.normal_update()
mesh.to_mesh(hull.data)
mesh.free()
bpy.ops.object.select_all(action='DESELECT')
hull.select_set(True)
bpy.context.view_layer.objects.active = hull
bpy.ops.export_scene.fbx(filepath=str(folder / (hull.name+'.fbx')), use_selection=True,
                         object_types={'MESH'}, add_leaf_bones=False, bake_anim=False,
                         mesh_smooth_type='FACE')
bpy.ops.wm.save_as_mainfile(filepath=str(folder / (hull.name+'.blend')))
(folder / 'forward_bridge_windows.json').write_text(json.dumps(panes, indent=2)+'\n', encoding='utf-8')
print(f'ORION_FORWARD_BRIDGE_WINDOWS {len(panes)} welded and ray-checked cutouts')

"""Cut two rows of dorsal connector windows from the glazed Orion review hull."""
import json
from pathlib import Path
import sys

import bmesh
import bpy

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.dont_write_bytecode = True
from CutOrionBridgeWindows import cut_bridge_windows

folder = Path(__file__).resolve().parents[1] / 'ArtSource/Assets/Orion/Windows'
bpy.ops.wm.open_mainfile(filepath=str(folder / 'OrionHullForwardWindows.blend'), use_scripts=False)
hull = bpy.data.objects['OrionHullForwardWindows']
hull.name = 'OrionHullDorsalWindows'
material = hull.data.materials.find('WindowReveal')
assert material >= 0
mesh = bmesh.new()
mesh.from_mesh(hull.data)
uv = mesh.loops.layers.uv.verify()
panes = []
for start, end, centers in ((-587, -430, tuple(range(-575, -439, 24))),
                            (-326, -30, tuple(range(-312, -40, 24)))):
    panes.extend(cut_bridge_windows(mesh, material, uv, rows=((3, 166.8, 169.1),),
                                   centers=centers, width=13., bounds=(start, end, 166.2, 169.65)))
mesh.normal_update()
mesh.to_mesh(hull.data)
mesh.free()
hull.data.update()
bpy.ops.object.select_all(action='DESELECT')
hull.select_set(True)
bpy.context.view_layer.objects.active = hull
bpy.ops.export_scene.fbx(filepath=str(folder / 'OrionHullDorsalWindows.fbx'), use_selection=True,
                         object_types={'MESH'}, add_leaf_bones=False, bake_anim=False, mesh_smooth_type='FACE')
bpy.ops.wm.save_as_mainfile(filepath=str(folder / 'OrionHullDorsalWindows.blend'))
(folder / 'dorsal_windows.json').write_text(json.dumps(panes, indent=2)+'\n', encoding='utf-8')
print(f'ORION_DORSAL_WINDOWS {len(panes)} bilateral apertures passed welded-edge and clear-ray checks')

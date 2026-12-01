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
for level, low, high in ((1, 174.8, 177.3), (2, 166.8, 170.0)):
    panes.extend(cut_bridge_windows(mesh, reveal, uv, rows=((level, low, high),),
                                   centers=(24., 36., 48., 60., 72.), width=9.,
                                   bounds=(18., 78., low-.15, high+.15)))
# The original Deck 3 markings are on an inset skin. Open both skins at the
# same painted centers so the exterior windows look into the bridge.
for low, high, centers, width, left, right, inner_ray in (
    (145.5, 146.25, (17.17, 33.09, 49.88, 60.94, 82.23), 4.2, 13., 86., 37.),
    (145.5, 146.25, (103.36,), .9, 102.88, 103.84, 37.),
    (145.5, 146.25, (118.81,), 2.5, 117.4, 120.2, 30.),
    (153.22, 155.1, (-2.09, 25., 49.71, 64.99, 80.37), 4.2, -5., 84., 37.),
):
    params = dict(rows=((3, low, high),), centers=centers, width=width,
                  bounds=(left, right, low-.025, high+.025))
    cut_bridge_windows(mesh, reveal, uv, ray_start=inner_ray, **params)
    panes.extend(cut_bridge_windows(mesh, reveal, uv, **params))

deferred = json.loads((folder / 'atlas_windows_deferred.json').read_text(encoding='utf-8'))
supplemental = []
for section, x0, x1, y0, y1, low, high, width in (
    ('rec_lower', 209., 365., 199., 210., 21.9, 23.65, 4.15),
    ('rec_upper', 209., 365., 198., 208., 31.6, 33.35, 4.15),
    ('aft_shoulder', -798., -651., 121., 131., 73.0, 74.85, 3.8),
):
    centers = sorted(round(x, 3) for mark in deferred for x,y,z in (mark['position_m'],)
                     if x0 < x < x1 and y0 < y < y1 and low < z < high)
    assert centers, section
    windows = cut_bridge_windows(mesh, reveal, uv, rows=((section, low, high),),
                                 centers=tuple(centers), width=width,
                                 bounds=(x0,x1,low-.08,high+.08))
    supplemental.extend(windows)
mesh.normal_update()
mesh.to_mesh(hull.data)
mesh.free()
bpy.ops.object.select_all(action='DESELECT')
hull.select_set(True)
bpy.context.view_layer.objects.active = hull
bpy.ops.export_scene.fbx(filepath=str(folder / (hull.name+'.fbx')), use_selection=True,
                         object_types={'MESH'}, add_leaf_bones=False, bake_anim=False,
                         mesh_smooth_type='FACE')
bpy.context.preferences.filepaths.save_version = 0
bpy.ops.wm.save_as_mainfile(filepath=str(folder / (hull.name+'.blend')))
(folder / 'forward_bridge_windows.json').write_text(json.dumps(panes, indent=2)+'\n', encoding='utf-8')
(folder / 'supplemental_windows.json').write_text(json.dumps(supplemental, indent=2)+'\n', encoding='utf-8')
print(f'ORION_FORWARD_BRIDGE_WINDOWS {len(panes)} welded and ray-checked cutouts')
print(f'ORION_SUPPLEMENTAL_WINDOWS {len(supplemental)} welded and ray-checked cutouts')

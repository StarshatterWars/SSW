"""Split the Orion launch bay into independently tiled meshes at its 2.23 km scale."""
from collections import defaultdict
from pathlib import Path
import json
import math

import bmesh
import bpy
from mathutils import Matrix, Vector
from mathutils.bvhtree import BVHTree


ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "ArtSource/Assets/Orion/Recovery/OrionHullDualRecovery.fbx"
OUTPUT = ROOT / "Saved/Phase6/OrionLaunchBayComponents"
SOURCE_REAR = -7.35
SOURCE_ENTRY = -9.6
LANE_SOURCE_X = (-.68, -.34, .34, .68)
RIB_BANDS = (-7.8047, -8.0130, -8.6187, -8.8270, -9.4326)
RIB_DEPTH = .04
FALCON_SCALE = 24.0 / 95.88
THUNDERBOLT_BEAM = 96.45 * FALCON_SCALE
TREAD = .31
MAX_RISER = .18
PARTS = {
    "Deck": (2.0, (.085, .105, .13)),
    "Ceiling": (3.0, (.21, .24, .27)),
    "PortWall": (2.5, (.20, .25, .30)),
    "StarboardWall": (2.5, (.20, .25, .30)),
    "CenterSpine": (2.0, (.16, .19, .23)),
    "BulkheadFrame": (2.0, (.25, .29, .32)),
}
PARTS.update({f"{side}Rib{index:02}": (2.0, (.26, .30, .34))
              for side in ("Port", "Starboard") for index in range(1, len(RIB_BANDS) + 1)})


def select(obj):
    bpy.ops.object.select_all(action="DESELECT")
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj


def export(obj):
    select(obj)
    bpy.ops.export_scene.fbx(filepath=str(OUTPUT / (obj.name + ".fbx")),
                             use_selection=True, object_types={"MESH"}, add_leaf_bones=False,
                             bake_anim=False, apply_unit_scale=True, mesh_smooth_type="FACE")


def keep_faces(obj, keep):
    mesh = bmesh.new()
    mesh.from_mesh(obj.data)
    bmesh.ops.delete(mesh, geom=[face for face in mesh.faces if face.index not in keep],
                     context="FACES_ONLY")
    bmesh.ops.delete(mesh, geom=[vertex for vertex in mesh.verts if not vertex.link_faces],
                     context="VERTS")
    mesh.to_mesh(obj.data)
    mesh.free()
    obj.data.update()


def preview_material(name, color):
    material = bpy.data.materials.new("OrionLaunch_" + name)
    material.diffuse_color = (*color, 1)
    material.use_nodes = True
    nodes = material.node_tree.nodes
    links = material.node_tree.links
    shader = nodes.get("Principled BSDF")
    shader.inputs["Base Color"].default_value = (*color, 1)
    shader.inputs["Metallic"].default_value = .55
    shader.inputs["Roughness"].default_value = .48
    uv = nodes.new("ShaderNodeUVMap")
    uv.uv_map = "SurfaceTile"
    noise = nodes.new("ShaderNodeTexNoise")
    noise.inputs["Scale"].default_value = 28.0
    bump = nodes.new("ShaderNodeBump")
    bump.inputs["Strength"].default_value = .17
    bump.inputs["Distance"].default_value = .015
    links.new(uv.outputs["UV"], noise.inputs["Vector"])
    links.new(noise.outputs["Fac"], bump.inputs["Height"])
    links.new(bump.outputs["Normal"], shader.inputs["Normal"])
    return material


BULKHEAD_METRES = 715.5
READY_ROOM_TRIM = {"BulkheadFrame", "CenterSpine", "Deck", "PortWall", "StarboardWall"}


def trim_at_fighter_doors(obj):
    mesh = bmesh.new()
    mesh.from_mesh(obj.data)
    bmesh.ops.bisect_plane(mesh, geom=[*mesh.verts, *mesh.edges, *mesh.faces],
                           dist=.00001, plane_co=(BULKHEAD_METRES, 0, 0),
                           plane_no=(1, 0, 0), clear_inner=True)
    bmesh.ops.delete(mesh, geom=[vertex for vertex in mesh.verts if not vertex.link_faces],
                     context="VERTS")
    assert all(vertex.co.x >= BULKHEAD_METRES - .001 for vertex in mesh.verts)
    mesh.to_mesh(obj.data)
    mesh.free()
    obj.data.update()


def clear_center_island_room(obj, floor):
    # Retain the original skin and framing outside the new walkable volume.
    zones = (
        ((725.9, 914.0), (-6.4, 6.4), (floor + .004, floor + 4.50)),
        # Rebuild both angled skin strips at the viewing level with window apertures.
        ((726.0, 914.0), (-13.35, 13.35), (floor + 4.60, floor + 9.10)),
        # Paired cutouts align across the island; FBX import mirrors Blender Y.
        ((723.20, 725.80), (-18.2, -11.7), (floor - .03, floor + 2.62)),
        ((723.20, 725.80), (11.7, 18.2), (floor - .03, floor + 2.62)),
        ((728.0, 732.0), (-1.70, 1.70), (floor + .01, floor + 4.80)),
    )
    mesh = bmesh.new()
    mesh.from_mesh(obj.data)
    removed = 0
    for bounds in zones:
        for axis, limits in enumerate(bounds):
            normal = Vector(tuple(float(i == axis) for i in range(3)))
            for limit in limits:
                bmesh.ops.bisect_plane(mesh, geom=[*mesh.verts, *mesh.edges, *mesh.faces],
                                       dist=.00001, plane_co=normal*limit, plane_no=normal)
        inside = [face for face in mesh.faces
                  if all(lo+.0001 < face.calc_center_median()[axis] < hi-.0001
                         for axis, (lo, hi) in enumerate(bounds))]
        removed += len(inside)
        bmesh.ops.delete(mesh, geom=inside, context="FACES_ONLY")
    bmesh.ops.delete(mesh, geom=[vertex for vertex in mesh.verts if not vertex.link_faces],
                     context="VERTS")
    mesh.to_mesh(obj.data)
    mesh.free()
    obj.data.update()
    print(f"ORION_ISLAND preserved exterior, trimmed {removed} room and access faces")


def clear_recovery_airspace(obj):
    """Trim the superseded hangar lining back to the authored recovery shell."""
    mesh = bmesh.new()
    mesh.from_mesh(obj.data)
    hangar = next(i for i, slot in enumerate(obj.material_slots) if slot.name == "Hangar")
    removed = 0
    for lane in (-259.374, 259.374):
        for start, end, half_width in ((-603.0, -436.0, 78.0), (-436.0, -335.0, 34.0)):
            bounds = ((start, end), (lane - half_width, lane + half_width), (-20.31, 19.10))
            for axis, limits in enumerate(bounds):
                normal = Vector(tuple(float(i == axis) for i in range(3)))
                for limit in limits:
                    bmesh.ops.bisect_plane(mesh, geom=[*mesh.verts, *mesh.edges, *mesh.faces],
                                           dist=.00001, plane_co=normal * limit, plane_no=normal)
            interior = [face for face in mesh.faces if face.material_index == hangar and
                        all(lo + .0001 < face.calc_center_median()[axis] < hi - .0001
                            for axis, (lo, hi) in enumerate(bounds))]
            removed += len(interior)
            bmesh.ops.delete(mesh, geom=interior, context="FACES_ONLY")
    bmesh.ops.delete(mesh, geom=[vertex for vertex in mesh.verts if not vertex.link_faces], context="VERTS")
    mesh.to_mesh(obj.data)
    mesh.free()
    obj.data.update()
    print(f"ORION_RECOVERY trimmed {removed} obsolete hangar faces from both bay volumes")


def tile_mesh(obj, name):
    pitch, color = PARTS[name]
    uv = obj.data.uv_layers.new(name="SurfaceTile", do_init=False)
    for polygon in obj.data.polygons:
        axis = max(range(3), key=lambda i: abs(polygon.normal[i]))
        u, v = ((1, 2), (0, 2), (0, 1))[axis]
        for index in polygon.loop_indices:
            point = obj.data.vertices[obj.data.loops[index].vertex_index].co
            uv.data[index].uv = (point[u] / pitch, point[v] / pitch)
        polygon.material_index = 0
    obj.data.uv_layers.active = uv
    uv.active_render = True
    obj.data.materials.clear()
    obj.data.materials.append(preview_material(name, color))
    if "Rib" in name:
        detail = obj.data.uv_layers.new(name="RibDetail", do_init=False)
        obj.data.uv_layers.active = detail
        select(obj)
        bpy.ops.object.mode_set(mode="EDIT")
        bpy.ops.mesh.select_all(action="SELECT")
        bpy.ops.uv.smart_project(island_margin=.025)
        bpy.ops.object.mode_set(mode="OBJECT")
        assert all(-.001 <= coordinate <= 1.001 for loop in detail.data for coordinate in loop.uv)
        obj.data.uv_layers.active = uv


def classify(center, normal, vertices):
    side = "Port" if center.x < 0 else "Starboard"
    if abs(center.x) > .72:
        for index, edge in enumerate(RIB_BANDS, start=1):
            if all(edge - RIB_DEPTH - .0002 <= v.y <= edge + .0002 for v in vertices):
                return f"{side}Rib{index:02}"
    if center.y > -7.47 and abs(normal.y) > .65:
        return "BulkheadFrame"
    if normal.z > .8 and center.z < -.16:
        return "Deck"
    if normal.z < -.8 and center.z > .16:
        return "Ceiling"
    if abs(center.x) < .20:
        return "CenterSpine"
    return side + "Wall"


def piece(collection, name, center, dimensions, material, bevel=0):
    bpy.ops.mesh.primitive_cube_add(size=1, location=center)
    obj = bpy.context.object
    obj.name = name
    obj.scale = dimensions
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    for owner in list(obj.users_collection):
        owner.objects.unlink(obj)
    collection.objects.link(obj)
    obj.data.materials.append(material)
    if bevel:
        modifier = obj.modifiers.new("Trim bevel", "BEVEL")
        modifier.width = bevel
        modifier.segments = 2
    return obj


def light_material(name, color):
    material = bpy.data.materials.new(name)
    material.use_nodes = True
    shader = material.node_tree.nodes.get("Principled BSDF")
    shader.inputs["Base Color"].default_value = (*color, 1)
    shader.inputs["Emission Strength"].default_value = 1.5
    shader.inputs["Emission Color"].default_value = (*color, 1)
    material.diffuse_color = (*color, 1)
    return material


def animated_light(material, normal, launch, start=48):
    shader = material.node_tree.nodes.get("Principled BSDF")
    for frame, color, level in ((1, normal, 1.5), (start - 1, normal, 1.5), (start, launch, 1.5)):
        material.diffuse_color = (*color, 1)
        material.keyframe_insert(data_path="diffuse_color", frame=frame)
        for name, value in (("Emission Color", (*color, 1)), ("Emission Strength", level)):
            socket = shader.inputs[name]
            socket.default_value = value
            socket.keyframe_insert(data_path="default_value", frame=frame)


def sequence_light(material, white, red, step):
    animated_light(material, white, tuple(channel * .14 for channel in red))
    shader = material.node_tree.nodes.get("Principled BSDF")
    for start in (50, 118, 186):
        for offset, color, strength in ((-1, .14, .35), (0, 1, 2.8), (7, 1, 2.8), (8, .14, .35)):
            frame = start + step * 2 + offset
            tint = tuple(channel * color for channel in red)
            material.diffuse_color = (*tint, 1)
            material.keyframe_insert(data_path="diffuse_color", frame=frame)
            for name, value in (("Emission Color", (*tint, 1)), ("Emission Strength", strength)):
                socket = shader.inputs[name]
                socket.default_value = value
                socket.keyframe_insert(data_path="default_value", frame=frame)


def add_launch_fittings(floor, ceiling, lane_centers, source_hull, scale):
    assert min(right - left for left, right in zip(lane_centers, lane_centers[1:])) > THUNDERBOLT_BEAM + 4
    def verify_floor(forward, lateral):
        origin = Vector((lateral / scale, -forward / scale, 0))
        hit, *_ = source_hull.ray_cast(origin, Vector((0, 0, -1)))
        assert hit and abs(hit.z * scale - floor) < .15, (forward, lateral, hit)

    for lateral in lane_centers:
        half_beam = THUNDERBOLT_BEAM * .5 + 2
        for forward in range(730, 901, 5):
            for x in (lateral - half_beam, lateral, lateral + half_beam):
                verify_floor(forward, x)
    layout = bpy.data.collections.new("Orion launch bay fittings")
    bpy.context.scene.collection.children.link(layout)
    frame = preview_material("BoothFrame", (.075, .096, .12))
    deck = preview_material("ControlDeck", (.15, .18, .20))
    glass = preview_material("TintedBoothGlass", (.065, .22, .29))
    shader = glass.node_tree.nodes.get("Principled BSDF")
    shader.inputs["Metallic"].default_value = .1
    shader.inputs["Transmission Weight"].default_value = .69
    shader.inputs["Roughness"].default_value = .15
    console = light_material("OrionLaunchConsole", (.025, .31, .42))
    white = (.82, .9, 1)
    red = (1, .045, .018)
    lamps = light_material("OrionLaunchWhiteRed", white)
    animated_light(lamps, white, red)
    for sign, side in ((-1, "Port"), (1, "Starboard")):
        y = sign * 82.9
        x = 782.0
        height = 2.7
        platform = floor + height
        assert abs(y) - 2.0 - max(abs(lane) for lane in lane_centers) > THUNDERBOLT_BEAM * .5 + 2
        booth = [
            ("Platform", (x, y, platform - .18), (8.0, 4.0, .36), deck),
            ("Roof", (x, y, platform + 3.1), (8.0, 4.0, .28), frame),
            ("DeckFacingGlass", (x, y-sign*1.90, platform + 1.80), (7.72, .10, 2.36), glass),
            ("ForwardGlass", (x+3.87, y, platform + 1.80), (.10, 3.70, 2.36), glass),
            ("AftGlass", (x-3.87, y-sign*.98, platform + 1.80), (.10, 1.70, 2.36), glass),
            ("OutboardWall", (x, y+sign*1.90, platform + 1.48), (7.72, .16, 2.98), frame),
        ]
        for label, center, size, material in booth:
            piece(layout, side + "Booth" + label, center, size, material, .025)
        for dx in (-3.9, 3.9):
            for dy in (-1.92, 1.92):
                piece(layout, side + "BoothSupport", (x+dx, y+dy, floor + (height-.36)*.5),
                      (.26, .26, height-.36), frame, .025)
                piece(layout, side + "BoothPost", (x+dx, y+dy, platform + 1.47), (.18, .18, 3.0), frame, .02)
        for dx in (-1.70, 1.70):
            piece(layout, side + "DeckFacingConsole", (x+dx, y-sign*1.6, platform+.53), (1.55,.83,1.06), frame, .065)
            piece(layout, side + "ConsoleScreen", (x+dx, y-sign*1.6, platform+1.08), (1.28,.63,.04), console, .02)
        steps = math.ceil(height / MAX_RISER)
        rise = height / steps
        assert rise <= MAX_RISER
        for forward in (x - 3.9, x + 3.9):
            for lateral in (y - 1.9, y + 1.9):
                verify_floor(forward, lateral)
        for index in range(steps):
            z = floor + (steps - 1 - index) * rise
            xx = x - 4.0 - (index + .5) * TREAD
            yy = y + sign * .88
            verify_floor(xx, yy)
            piece(layout, f"{side}BoothStair{index+1:02}", (xx, yy, z - .09), (TREAD,1.90,.18), deck, .008)
            for offset in (-.95, .95):
                piece(layout, side + "StairGlass", (xx,yy+offset,z+.49), (TREAD,.04,.99), glass)
        for xx in range(720, 931, 15):
            for offset in (20.0, 74.0):
                piece(layout, side + "CeilingFixture", (xx, sign*offset, ceiling-.31), (5.55,1.75,.6), frame, .07)
                piece(layout, side + "CeilingLens", (xx, sign*offset, ceiling-.635), (5.10,1.38,.065), lamps, .025)
        for xx in range(722, 924, 7):
            piece(layout, side + "EdgeStrip", (xx, sign*81.0, floor+.045), (6.94,.16,.075), lamps, .012)
    for lane, lateral in enumerate(lane_centers, start=1):
        for index, x in enumerate(range(725, 931, 7)):
            material = light_material(f"Lane{lane}Step{index:02}", white)
            sequence_light(material, white, red, index)
            piece(layout, f"Lane{lane}Center{index:02}", (x,lateral,floor+.055), (1.8,.32,.09), material, .025)
    print(f"Two mirrored booths with {steps} stair treads each; four lane rows; white/red ceiling and edge fixtures")
    return layout


def main():
    OUTPUT.mkdir(parents=True, exist_ok=True)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=str(SOURCE))
    hull, = (obj for obj in bpy.context.selected_objects if obj.type == "MESH")
    points = [hull.matrix_world @ vertex.co for vertex in hull.data.vertices]
    length = max(v.y for v in points) - min(v.y for v in points)
    scale = 2230.0 / length
    transform = Matrix.Rotation(math.pi / 2, 4, "Z") @ Matrix.Scale(scale, 4)
    normal_frame = hull.matrix_world.to_3x3().inverted().transposed()
    original = BVHTree.FromPolygons(points, [tuple(p.vertices) for p in hull.data.polygons])
    floor_point, *_ = original.ray_cast(Vector((.68, -8.2, 0)), Vector((0, 0, -1)))
    ceiling_point, *_ = original.ray_cast(Vector((.68, -8.2, 0)), Vector((0, 0, 1)))
    assert floor_point and ceiling_point
    lane_centers = [x * scale for x in LANE_SOURCE_X]
    fittings = add_launch_fittings(floor_point.z * scale, ceiling_point.z * scale, lane_centers, original, scale)
    parts = defaultdict(set)
    for polygon in hull.data.polygons:
        vertices = [points[i] for i in polygon.vertices]
        center = sum(vertices, Vector()) / len(vertices)
        if polygon.material_index != 1 or abs(center.x) >= 1.2 or abs(center.z) >= .27:
            continue
        if SOURCE_ENTRY < center.y < SOURCE_REAR:
            name = classify(center, (normal_frame @ polygon.normal).normalized(), vertices)
            parts[name].add(polygon.index)
    selected = set().union(*parts.values())
    assert len(selected) == 415, f"Unexpected source geometry: {len(selected)} launch-bay faces"
    assert set(parts) == set(PARTS), parts.keys()
    assert sum(map(len, parts.values())) == len(selected)
    rib_counts = [len(parts[name]) for name in parts if "Rib" in name]
    assert len(rib_counts) == 10 and len(set(rib_counts)) == 1, rib_counts

    meshes = []
    for name, indices in sorted(parts.items()):
        obj = hull.copy()
        obj.data = hull.data.copy()
        obj.name = "OrionLaunch" + name
        bpy.context.collection.objects.link(obj)
        keep_faces(obj, indices)
        obj.data.transform(transform @ obj.matrix_world)
        obj.matrix_world = Matrix.Identity(4)
        obj.data.update()
        tile_mesh(obj, name)
        assert len(obj.data.polygons) == len(indices)
        assert len(obj.data.uv_layers) >= 2
        if name in READY_ROOM_TRIM:
            trim_at_fighter_doors(obj)
            if not obj.data.polygons:
                bpy.data.objects.remove(obj, do_unlink=True)
                continue
        if name == "CenterSpine":
            clear_center_island_room(obj, floor_point.z * scale)
        meshes.append(obj)
        print(f"{obj.name}: {len(indices)} faces, {PARTS[name][0]} m tile pitch")

    keep_faces(hull, set(range(len(hull.data.polygons))) - selected)
    hull.name = "OrionHullWithoutLaunchInterior"
    hull.data.transform(transform @ hull.matrix_world)
    hull.matrix_world = Matrix.Identity(4)
    clear_recovery_airspace(hull)
    scene = bpy.context.scene
    scene.unit_settings.system = "METRIC"
    for obj in [hull, *meshes]:
        export(obj)
    print("Lane centers across bay (m):", [round(x, 2) for x in lane_centers])
    bpy.ops.object.select_all(action="DESELECT")
    for obj in fittings.objects:
        obj.select_set(True)
    bpy.context.view_layer.objects.active = next(iter(fittings.objects))
    bpy.ops.export_scene.fbx(filepath=str(OUTPUT / "OrionLaunchFittings.fbx"), use_selection=True,
                             object_types={"MESH"}, add_leaf_bones=False, bake_anim=False)
    (OUTPUT / "fittings.json").write_text(json.dumps({
        "floor": floor_point.z * scale,
        "lane_centers": lane_centers,
        "parts": [obj.name for obj in meshes],
        "fittings": [
            {"name": obj.name, "center": list(obj.location), "size": list(obj.dimensions),
             "material": obj.data.materials[0].name}
            for obj in fittings.objects
        ],
    }, indent=2), encoding="utf-8")

    hull.hide_set(True)
    hull.hide_render = True
    scene.render.engine = "BLENDER_WORKBENCH"
    scene.display.shading.light = "STUDIO"
    scene.display.shading.color_type = "MATERIAL"
    scene.display.shading.show_cavity = True
    scene.render.resolution_x = 1080
    scene.render.resolution_y = 520
    scene.render.resolution_percentage = 100
    bpy.ops.object.camera_add()
    camera = bpy.context.object
    camera.data.clip_end = 4000
    camera.data.lens = 20
    scene.camera = camera
    for label, eye, target in (
        ("Entry", (934, 0, -4), (705, 0, 0)),
        ("Bulkhead", (696, 48, 3), (906, 38, 1)),
        ("Port", (892, -80, 4), (740, -35, -6)),
        ("Starboard", (892, 80, 4), (740, 35, -6)),
        ("Booth", (813, 69, -11), (778, 91, -17)),
    ):
        camera.location = eye
        camera.rotation_euler = (Vector(target) - camera.location).to_track_quat("-Z", "Y").to_euler()
        scene.render.filepath = str(OUTPUT / (label + ".png"))
        bpy.ops.render.render(write_still=True)
    scene.frame_set(83)
    camera.location = (925, 24, -3)
    camera.rotation_euler = (Vector((715, 23, -16)) - camera.location).to_track_quat("-Z", "Y").to_euler()
    scene.render.filepath = str(OUTPUT / "LaunchRed.png")
    bpy.ops.render.render(write_still=True)
    scene.frame_set(1)
    bpy.ops.wm.save_as_mainfile(filepath=str(OUTPUT / "OrionLaunchBayComponents.blend"))


if __name__ == "__main__":
    main()

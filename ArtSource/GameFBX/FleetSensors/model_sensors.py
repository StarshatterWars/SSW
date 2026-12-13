"""Fit original game sensor equipment to the four source hulls."""
from pathlib import Path
from math import sin, cos, pi
import os
import sys
import bpy
from mathutils import Vector
from mathutils.bvhtree import BVHTree

sys.path.insert(0, r"C:/Users/Carlo/.codex/skills/blender-modeler/scripts")
import modelkit as mk

out = Path(__file__).resolve().parent
qa = Path("D:/SSW/Saved/MedicalFrigateQA")
for hull_name, role in (("Spectre","EW"), ("Volnaris","EW"), ("Jackal","SWACS"), ("Zodiac","SWACS")):
    if os.environ.get("SSW_FLEET_SENSOR_HULL", hull_name) != hull_name:
        continue
    if not (qa / (hull_name + ".fbx")).exists():
        continue
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=str(qa / (hull_name + ".fbx")))
    hull = max((o for o in bpy.context.scene.objects if o.type=="MESH" and not o.name.startswith(("UCX_", "UBX_"))),
               key=lambda o: len(o.data.vertices))
    for obj in bpy.context.scene.objects:
        if obj != hull:
            obj.hide_render = True
    xyz = [hull.matrix_world @ v.co for v in hull.data.vertices]
    lo = Vector(tuple(min(v[i] for v in xyz) for i in range(3)))
    hi = Vector(tuple(max(v[i] for v in xyz) for i in range(3)))
    span = hi-lo
    center = (hi+lo)/2
    width = min(span.x, span.y)
    tree = BVHTree.FromObject(hull, bpy.context.evaluated_depsgraph_get())
    material = mk.material("SensorGunmetal",(.11,.15,.17), metallic=.67, roughness=.41)
    radar = mk.material("SensorCeramic",(.15,.23,.25), metallic=.22, roughness=.47)
    metal = mk.material("SensorTitanium",(.32,.37,.42), metallic=.7, roughness=.35)
    parts = []

    def box(name, location, size, mat, rotation=(0,0,0)):
        obj = mk.box(name,size,location=location,rotation=rotation)
        mk.finish(obj,bevel=min(size)*.12)
        obj.data.materials.append(mat)
        parts.append(obj)
        return obj

    def roof(y, x=center.x):
        top = Vector((x,y,hi.z+width))
        local = hull.matrix_world.inverted() @ top
        hit, _, _, _ = tree.ray_cast(local, hull.matrix_world.inverted().to_3x3() @ Vector((0,0,-1)))
        if hit is None:
            return None
        return (hull.matrix_world @ hit).z

    width_fraction = {"Spectre": .24, "Volnaris": .35, "Jackal": .26, "Zodiac": .26}
    w = width * width_fraction[hull_name]
    positions = [center.y + span.y*i for i in (0,-.12,.12,-.21,.21)]
    chosen = next((y for y in positions if roof(y) is not None), None)
    if chosen is None:
        raise RuntimeError(f"No dorsal surface on {hull_name}")
    x, y, base = center.x, chosen, roof(chosen)
    assert base is not None and lo.z <= base <= hi.z
    print("SENSOR MOUNT", hull_name, (x,y,base), tuple(span))

    if role == "SWACS":
        # Sample the stock hull around the saddle and tuck its skirt into the skin.
        rings = []
        for i in range(32):
            angle = i * pi / 16
            sx, sy = x + cos(angle)*w*.43, y + sin(angle)*w*.86
            skin_z = roof(sy, sx)
            assert skin_z is not None, (hull_name, "radome saddle outside hull", sx, sy)
            rings.append(((sx,sy,skin_z-w*.035),
                          (x+cos(angle)*w*.32,y+sin(angle)*w*.34,base+w*.114)))
        vertices = [v for pair in rings for v in pair]
        faces = [tuple(range(62,-1,-2)), tuple(range(1,64,2))]
        for i in range(32):
            a, b = i*2, ((i+1)%32)*2
            faces.append((a,b,b+1,a+1))
        mesh = bpy.data.meshes.new("Hull-contoured radome saddle")
        mesh.from_pydata(vertices, [], faces)
        mesh.update()
        saddle = bpy.data.objects.new(mesh.name, mesh)
        bpy.context.collection.objects.link(saddle)
        mesh.materials.append(material)
        parts.append(saddle)
        for name, z, dims, mat in (
            ("SWACS circular radome", base+w*.184, (w*.61,w*.61,w*.095), radar),
            ("Radome aperture band", base+w*.158, (w*.595,w*.595,w*.034), metal),
        ):
            bpy.ops.mesh.primitive_uv_sphere_add(segments=32, ring_count=12, location=(x,y,z))
            part=bpy.context.object
            part.name=name
            part.scale=dims
            part.data.materials.append(mat)
            for poly in part.data.polygons:
                poly.use_smooth=True
            parts.append(part)
        for side in (-1,1):
            box("Aerial mount", (x+side*w*.22,y-w*.34,base+w*.106),
                (w*.065,w*.12,w*.12), material)
            box("Horizontal blade aerial", (x+side*w*.24,y-w*.48,base+w*.167),
                (w*.036,w*.34,w*.025), metal, (0,0,side*12))
    elif hull_name == "Volnaris":
        # Separate shallow sensor shoulders follow the dorsal hull on both sides.
        # Each blank is defined on the hull surface so the stock centerline stays clear.
        outline = ((.18,-.78),(.61,-.62),(.69,-.41),(.61,.70),(.39,.92),(.18,.68))
        probes = (*outline, *((.47,dy) for dy in (-.36,0,.36)),
                  *((.24,dy) for dy in (-.65,-.52,0,.52,.65)))
        fit = next(
            ((position, span_width) for span_width in (w,w*.84,w*.7,w*.55)
             for position in (y,y+w*.36,y-w*.36,y+w*.70,y-w*.70)
             if all(roof(position+dy*span_width,x+side*dx*span_width) is not None
                    for side in (-1,1) for dx,dy in probes)),
            None)
        assert fit is not None, "No continuous Volnaris skin under paired shoulders"
        y, w = fit
        base = roof(y)
        print("VOLNARIS CONFORMAL FIT", y, w)
        for side in (-1, 1):
            vertices = []
            for lateral, along in outline:
                sx, sy = x+side*w*lateral, y+w*along
                skin_z = roof(sy,sx)
                assert skin_z is not None, (hull_name,"shoulder lies outside hull",sx,sy)
                vertices.extend(((sx,sy,skin_z-.094*w),(sx,sy,skin_z+.11*w)))
            faces = [tuple(range(10,-1,-2)),tuple(range(1,12,2))]
            for i in range(6):
                a, b = i*2, ((i+1)%6)*2
                faces.append((a,b,b+1,a+1))
            if side < 0:
                faces = [tuple(reversed(face)) for face in faces]
            mesh = bpy.data.meshes.new("Conformal radar shoulder")
            mesh.from_pydata(vertices, [], faces)
            mesh.update()
            housing = bpy.data.objects.new(mesh.name,mesh)
            bpy.context.collection.objects.link(housing)
            mesh.materials.append(material)
            mk.finish(housing, bevel=w*.015)
            parts.append(housing)
            for along in (-.36,0,.36):
                sx, sy = x+side*w*.47, y+along*w
                skin_z = roof(sy,sx)
                box("Flush radar tile",(sx,sy,skin_z+w*.115),(w*.23,w*.23,w*.034),
                    radar,(0,0,side*-11))
            sx = x+side*w*.24
            aerial_z = max(roof(y+offset*w,sx) for offset in (-.65,0,.65)) + w*.17
            for offset in (-.52,.52):
                sy = y+offset*w
                attach_z = roof(sy,sx)+w*.09
                box("Aerial mount",(sx,sy,(attach_z+aerial_z)/2),
                    (w*.05,w*.07,aerial_z-attach_z+w*.03),material)
            box("Longitudinal horizontal aerial",(sx,y,aerial_z),(w*.032,w*1.49,w*.027),metal)
    else:
        vertices = []
        for z, radius in ((-.21,.61),(.025,.60),(.26,.46),(.49,.43),(.61,.32)):
            for i in range(8):
                angle = pi/8 + i*pi/4
                sx, sy = x+w*radius*cos(angle), y+w*radius*sin(angle)
                skin_z = roof(sy, sx)
                level = min(base+w*z, skin_z-w*.028) if z < 0 and skin_z is not None else base+w*z
                vertices.append((sx, sy, level))
        faces = [tuple(reversed(range(8))), tuple(range(32,40))]
        for row in range(4):
            for i in range(8):
                a = row*8+i
                b = row*8+(i+1)%8
                faces.append((a,b,b+8,a+8))
        skin = bpy.data.meshes.new("Tapered EW array housing")
        skin.from_pydata(vertices, [], faces)
        skin.update()
        housing = bpy.data.objects.new(skin.name, skin)
        bpy.context.collection.objects.link(housing)
        skin.materials.append(material)
        mk.finish(housing, bevel=w*.012)
        parts.append(housing)
        for face in range(4):
            a = pi*face/2
            for tier in (0,1):
                z = base+w*(.315+tier*.105)
                location=(x+cos(a)*w*.406,y+sin(a)*w*.406,z)
                box(f"Radar face {face+1}, row {tier+1}", location, (w*.057,w*.31,w*.087), radar, (0,0,90*face))
    if hull_name == "Spectre":
        for sy, length in ((-.29,1.39),(0,1.15),(.29,1.49)):
            beam_y = y + sy*w
            for side in (-1,1):
                box("Low antenna mount", (x+side*w*.20,beam_y,base+w*.59),
                    (w*.066,w*.05,w*.16), material)
            box("Horizontal antenna boom", (x,beam_y,base+w*.67),
                (w*length,w*.029,w*.027), metal)
            for side in (-1,1):
                box("Horizontal antenna element", (x+side*w*length*.43,beam_y,base+w*.671),
                    (w*.029,w*.157,w*.029), metal)

    bpy.ops.object.select_all(action="DESELECT")
    for part in parts:
        part.select_set(True)
        bpy.context.view_layer.objects.active=part
        for mod in list(part.modifiers):
            bpy.ops.object.modifier_apply(modifier=mod.name)
    bpy.context.view_layer.objects.active=parts[0]
    bpy.ops.object.join()
    mesh=bpy.context.object
    mesh.name=f"SM_{hull_name}{role}Sensors"
    bpy.ops.object.transform_apply(location=True,rotation=True,scale=True)
    bpy.ops.export_scene.fbx(filepath=str(out / (mesh.name+".fbx")), use_selection=True, mesh_smooth_type="FACE")

    scene=bpy.context.scene
    scene.render.engine="BLENDER_WORKBENCH"
    scene.display.shading.color_type="MATERIAL"
    scene.display.shading.show_cavity=True
    scene.display.shading.cavity_type="BOTH"
    for label,sign in (("Port",1),("Starboard",-1)):
        distance=max(span)
        target=Vector((x,y,base+w*.3))
        bpy.ops.object.camera_add(location=target+Vector((sign*.40,-.55,.42))*distance)
        camera=bpy.context.object
        camera.rotation_euler=(target-camera.location).to_track_quat("-Z","Y").to_euler()
        camera.data.type="ORTHO"
        camera.data.ortho_scale=distance*.98
        camera.data.clip_end=distance*10
        scene.camera=camera
        scene.render.resolution_x=960
        scene.render.resolution_y=620
        scene.render.resolution_percentage=100
        scene.render.filepath=str(qa/f"{hull_name}{role}_{label}.png")
        bpy.ops.render.render(write_still=True)
    bpy.ops.wm.save_as_mainfile(filepath=str(out/f"{hull_name}{role}.blend"))


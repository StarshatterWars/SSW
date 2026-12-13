"""Model and animate the paired Orion launch-lift mechanism in Blender."""
from math import radians, sqrt
from pathlib import Path

import bpy
from mathutils import Vector

ROOT = Path(__file__).resolve().parents[1]
OUTPUT = ROOT / 'ArtSource/Assets/Orion/Decks/LaunchLift'
PLATFORM_LENGTH, PLATFORM_WIDTH = 90., 60.
ARM_LENGTH = 45.
PLATFORM_TRAVEL = 34.618253
COLLAPSED_HEIGHT = 8.
STATIONS = (-22.5, 22.5)
BANKS = (-16., 16.)

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.unit_settings.system = 'METRIC'
scene.frame_start, scene.frame_end = 1, 145
scene.render.fps = 24


def material(name, color, metal):
    mat = bpy.data.materials.new(name)
    mat.diffuse_color = (*color, 1.)
    mat.use_nodes = True
    shader = mat.node_tree.nodes.get('Principled BSDF')
    shader.inputs['Base Color'].default_value = (*color, 1.)
    shader.inputs['Metallic'].default_value = metal
    shader.inputs['Roughness'].default_value = .52
    return mat


steel = material('Deck steel', (.16, .19, .23), .6)
ram = material('Hydraulic steel', (.43, .47, .51), .7)
link = material('Scissor links', (.36, .18, .036), .6)
dark = material('Guide and pivot housings', (.045, .053, .063), .65)


def box(name, size, position, mat, bevel=.12):
    bpy.ops.mesh.primitive_cube_add(size=1., location=position)
    obj = bpy.context.object
    obj.name = name
    obj.dimensions = size
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    obj.data.materials.append(mat)
    edge = obj.modifiers.new('Beveled steel edges', 'BEVEL')
    edge.width, edge.segments = bevel, 2
    obj.modifiers.new('Face normals', 'WEIGHTED_NORMAL')
    return obj


def cylinder(name, radius, length, mat):
    bpy.ops.mesh.primitive_cylinder_add(vertices=24, radius=radius, depth=length)
    obj = bpy.context.object
    obj.name = name
    obj.data.materials.append(mat)
    return obj


def pose_span(obj, a, b, frame, nominal=None):
    a, b = Vector(a), Vector(b)
    obj.location = (a+b)/2
    obj.rotation_mode = 'QUATERNION'
    obj.rotation_quaternion = (b-a).to_track_quat('Z', 'Y')
    if nominal is not None:
        obj.scale.z = (b-a).length/nominal
        obj.keyframe_insert('scale', frame=frame)
    obj.keyframe_insert('location', frame=frame)
    obj.keyframe_insert('rotation_quaternion', frame=frame)


deck = box('90 m by 60 m platform', (PLATFORM_LENGTH, PLATFORM_WIDTH, 1.4), (0,0,0), steel)
base = box('Fixed pit base', (88., 51., 1.2), (0,0,-.6), dark)
assemblies = []
for bank in BANKS:
    for station in STATIONS:
        name = f'{bank:+.0f} m bank, {station:+.0f} m station'
        box(f'{name} lower slide rail', (44.8, 4.1, .8), (station, bank, .25), dark)
        top = box(f'{name} upper slide rail', (44.8, 4.1, .8), (station, bank, 0), dark)
        arms = [box(f'{name} {part} arm', (2.4, 1.9, ARM_LENGTH), (0,0,0), link)
                for part in ('left', 'right')]
        pins = [cylinder(f'{name} {part} pin', 1.15, 4.1, dark)
                for part in ('lower A', 'lower B', 'cross pivot', 'upper A', 'upper B')]
        piston = cylinder(f'{name} piston', .54, 1., ram)
        barrel = cylinder(f'{name} hydraulic barrel', 1.02, 13., dark)
        assemblies.append((station, bank, top, arms, pins, piston, barrel))


for frame in range(scene.frame_start, scene.frame_end + 1):
    t = (frame - scene.frame_start) / (scene.frame_end - scene.frame_start)
    t = 2*t if t <= .5 else 2*(1-t)
    height = COLLAPSED_HEIGHT + PLATFORM_TRAVEL*t*t*(3.-2.*t)
    half = sqrt(ARM_LENGTH**2-height**2)/2
    assert 2*half < STATIONS[1]-STATIONS[0]
    deck.location.z = height+1.65
    deck.keyframe_insert('location', frame=frame)
    for x,y,rail,arms,pins,piston,barrel in assemblies:
        rail.location.z = height+.65
        rail.keyframe_insert('location', frame=frame)
        bottom_a, bottom_b = Vector((x-half,y-1,.65)), Vector((x+half,y+1,.65))
        top_a, top_b = Vector((x-half,y+1,height+.65)), Vector((x+half,y-1,height+.65))
        assert abs((top_b-bottom_a).length-ARM_LENGTH)<1e-4
        assert abs((top_a-bottom_b).length-ARM_LENGTH)<1e-4
        assert max(abs(bottom_a.x),abs(bottom_b.x))<PLATFORM_LENGTH/2
        pose_span(arms[0],bottom_a,top_b,frame)
        pose_span(arms[1],bottom_b,top_a,frame)
        pivot=(bottom_a+top_b+bottom_b+top_a)/4
        for pin,point in zip(pins,(bottom_a,bottom_b,pivot,top_a,top_b)):
            pose_span(pin,point-Vector((0,1,0)),point+Vector((0,1,0)),frame)
        fixed=Vector((x-13.,y+3.7,.9))
        rod_end=pivot+Vector((0,3.7,0))
        barrel_end=fixed+(rod_end-fixed).normalized()*13
        pose_span(barrel,fixed,barrel_end,frame)
        pose_span(piston,barrel_end,rod_end,frame,1.)

scene.frame_set(73)
bpy.ops.object.camera_add(location=(116,-118,82))
camera = bpy.context.object
camera.rotation_euler = (Vector((0,0,19))-camera.location).to_track_quat('-Z','Y').to_euler()
camera.data.type = 'ORTHO'
camera.data.ortho_scale = 135.
scene.camera = camera
scene.render.engine = 'BLENDER_WORKBENCH'
scene.display.shading.color_type = 'MATERIAL'
scene.display.shading.show_cavity = True
scene.display.shading.show_shadows = True
scene.render.resolution_x = 1300
scene.render.resolution_y = 900
scene.render.resolution_percentage = 100
scene.render.filepath = str(OUTPUT/'OrionLaunchLiftPreview.png')
bpy.ops.wm.save_as_mainfile(filepath=str(OUTPUT/'OrionLaunchLift.blend'))
bpy.ops.render.render(write_still=True)
print(f'ORION_SCISSOR_CLEARANCE {PLATFORM_LENGTH:g} x {PLATFORM_WIDTH:g} m, {PLATFORM_TRAVEL:.3f} m travel, constant {ARM_LENGTH:g} m arms')

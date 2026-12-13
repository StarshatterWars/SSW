"""Ready-room layout in metres, sharing the launch review's carrier frame."""
import json
from pathlib import Path

import bpy
from mathutils import Vector

ROOT = Path(__file__).resolve().parents[1]
REVIEW = ROOT / "Saved/Phase6/OrionLaunchBayComponents"
OUT = ROOT / "Saved/Phase6/OrionReadyRoomBlockout"

bpy.ops.wm.read_factory_settings(use_empty=True)
OUT.mkdir(parents=True, exist_ok=True)
layout = json.loads((REVIEW / "fittings.json").read_text())
floor = layout["floor"]
lanes = layout["lane_centers"]
wall = 715.5
length, width, height = 120.0, 220.0, 34.0
lift_length, lift_width = 42.0, 36.0
ship_length, ship_width = 118.5 * 24 / 95.88, 96.45 * 24 / 95.88
assert lift_length >= ship_length + 8 and lift_width >= ship_width + 8
assert min(b-a for a,b in zip(lanes, lanes[1:])) > ship_width + 4
assert all(17.5 < abs(y)-ship_width/2 and abs(y)+ship_width/2 < 78.4 for y in lanes)


def collection(name):
    result = bpy.data.collections.new(name)
    bpy.context.scene.collection.children.link(result)
    return result


room = collection("Ready room")
workshops = collection("Side workshops")
guides = collection("Routes and simulation references")
roof = collection("Roof")


def box(group, name, center, size, color):
    bpy.ops.mesh.primitive_cube_add(size=1, location=center)
    obj = bpy.context.object
    obj.name, obj.scale, obj.color = name, size, (*color, 1)
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    for owner in list(obj.users_collection):
        owner.objects.unlink(obj)
    group.objects.link(obj)
    return obj


steel, deck = (.19,.24,.29), (.12,.16,.19)
blue, amber, green = (.15,.57,.76), (.85,.53,.12), (.28,.72,.47)
rear = wall - length
lift_front = wall - 14
lift_back = lift_front - lift_length
box(room, "Raised lift, flush with ready-room deck",
    ((lift_front+lift_back)/2, 0, floor-.25), (lift_length,lift_width,.5), amber)
for name, x0,x1,y0,y1 in (
    ("Rear deck",rear,lift_back,-110,110), ("Bulkhead apron",lift_front,wall,-110,110),
    ("Port deck",lift_back,lift_front,-110,-18), ("Starboard deck",lift_back,lift_front,18,110),
):
    box(room,name,((x0+x1)/2,(y0+y1)/2,floor-.5),(x1-x0,y1-y0,1),deck)
box(room,"Aft wall",(rear-.5,0,floor+height/2),(1,width,height),steel)
box(roof,"High bay ceiling",(wall-length/2,0,floor+height+.5),(length,width,1),steel)
for sign, side in ((-1,"Port"),(1,"Starboard")):
    box(room,side+" outer wall",(wall-length/2,sign*110.5,floor+height/2),(length,1,height),steel)
    for i, purpose in enumerate(("Repair","Rearm","Inspection")):
        x = rear+18+i*30
        # Three-sided modules open onto the common hangar.
        for dx in (-13,13):
            box(workshops,side+" "+purpose+" partition",(x+dx,sign*97,floor+4.5),(.5,26,9),steel)
        box(workshops,side+" "+purpose+" roof",(x,sign*97,floor+9),(26,26,.5),steel)
        box(workshops,side+" "+purpose+" bench",(x,sign*104,floor+.6),(8,1.2,1.2),deck)
    for x, name in ((rear+8,"Mission selection"),(rear+12,"Fighter loadout"),(rear+16,"Flight Management")):
        box(workshops,side+" "+name+" station backing",(x,sign*85,floor+1.4),(2,.4,2.8),steel)
        box(workshops,side+" "+name+" wall station",(x,sign*84.74,floor+1.5),(1.5,.18,1.15),blue)
    for low, high in ((0,17.5),(78.4,110)):
        box(room,side+" bulkhead infill",(wall,sign*(low+high)/2,floor+17),(1,high-low,34),steel)
    box(room,side+" fighter opening header",(wall,sign*(17.5+78.4)/2,floor+25.25),
        (1,78.4-17.5,17.5),steel)

for index, y in enumerate(lanes,1):
    assert abs(y) + ship_width/2 + 2 < 84
    box(guides,f"Lane {index} tow guide",(wall-23,y,floor+.015),(46,.32,.03),blue)
box(guides,"Shared transfer apron",(wall-49,0,floor+.018),(.4,160,.036),blue)

design = next(row for row in json.loads((ROOT/"Content/GameData/Ships/ships.json").read_text(encoding="utf-8-sig"))
              if row["ShipName"] == "Orion")
spots = []
for launch_deck in (d for d in design["FlightDeck"] if d["bLaunchDeck"]):
    for index, slot in enumerate(launch_deck["Slots"]):
        p = slot["Location"]
        obj = bpy.data.objects.new(f'{launch_deck["Name"]} / sim slot {index+1}', None)
        guides.objects.link(obj)
        obj.empty_display_type = "CUBE"
        obj.empty_display_size = 1.5
        obj.location = (p["Z"],p["X"],p["Y"])
        obj["sim_deck"], obj["sim_slot"] = launch_deck["Name"], index
        obj["filter_mask"] = slot["FilterMask"]
        spots.append({"deck":launch_deck["Name"],"slot":index,"location":list(obj.location),"mask":slot["FilterMask"]})
assert len(spots) == 6 and sum(spot["mask"] == 7 for spot in spots) == 4

scene = bpy.context.scene
scene.unit_settings.system = "METRIC"
scene.render.engine = "BLENDER_WORKBENCH"
scene.display.shading.light = "STUDIO"
scene.display.shading.color_type = "OBJECT"
scene.display.shading.show_cavity = True
scene.render.resolution_x, scene.render.resolution_y = 1200, 750
bpy.ops.object.camera_add()
camera = bpy.context.object
camera.data.clip_end = 1500
scene.camera = camera
for name, eye, aim, ortho in (
    ("Layout",(649,0,290),(649,0,floor),375),
    ("FromBulkhead",(698,49,floor+12),(620,92,floor+5),None),
    ("TowRoutes",(618,0,floor+15),(716,4,floor+8),None),
):
    for obj in roof.objects:
        obj.hide_render = ortho is not None
    for obj in workshops.objects:
        if obj.name.endswith(" roof"):
            obj.hide_render = ortho is not None
    camera.location = eye
    camera.rotation_euler = (Vector(aim)-camera.location).to_track_quat("-Z","Y").to_euler()
    camera.data.type = "ORTHO" if ortho else "PERSP"
    if ortho:
        camera.data.ortho_scale = ortho
    else:
        camera.data.lens = 18
    scene.render.filepath = str(OUT/(name+".png"))
    bpy.ops.render.render(write_still=True)
bpy.ops.wm.save_as_mainfile(filepath=str(OUT/"OrionReadyRoom.blend"))
(OUT/"measurements.json").write_text(json.dumps({
    "room_m":[length,width,height], "lift_m":[lift_length,lift_width],
    "thunderbolt_normalized_m":[ship_length,ship_width],
    "lane_centers_m":lanes, "existing_sim_spots":spots,
},indent=2))

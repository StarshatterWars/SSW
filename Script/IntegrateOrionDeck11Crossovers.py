"""Fit the verified Deck 11 crossover geometry to the live bridge connector."""
from math import pi
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ExportOrionLaunchLayout import export_layout
from DressOrionOfficerInteriorWalls import dress_walls

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
base = 'Orion live Deck 11 crossovers'
portals = base + ' fitted portals'
review = 'Orion circulation blockout/Deck 11 / '
join = 12100
future_portals = (-700,-265,-55,57)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCirculationReview')
scene = actors.get_all_level_actors()
routes = sorted({round(actor.get_actor_location().x/100) for actor in scene
                 if str(actor.get_folder_path()).startswith(review)
                 and actor.get_actor_label() == 'Side corridor connector ceiling'})
assert len(routes) == 10, routes
rows = []
for actor in scene:
    folder = str(actor.get_folder_path())
    if not folder.startswith(review):
        continue
    label = actor.get_actor_label()
    point = actor.get_actor_location()
    center, extent = actor.get_actor_bounds(False)
    transform = actor.get_actor_transform()
    if folder.endswith('Main crew passage'):
        attached = any(abs(point.x-x*100) <= 266 for x in routes) and abs(point.y) >= 285
        if (abs(point.y) >= 285 and any(abs(point.x-x*100) < 10 for x in future_portals)
                and (label in ('Bulkhead opening header','Wayfinder backing')
                     or isinstance(actor, unreal.TextRenderActor))):
            continue
        if point.x >= join and label == 'Bulkhead opening header':
            continue
        if abs(point.y) > 315 and not attached:
            continue
        if center.x-extent.x >= join and not attached:
            continue
        if isinstance(actor, unreal.StaticMeshActor) and not attached and center.x+extent.x>join:
            left = center.x-extent.x
            assert actor.static_mesh_component.static_mesh.get_name() == 'Cube', label
            transform.translation = unreal.Vector((left+join)/2,point.y,point.z)
            scale = transform.scale3d
            scale.x *= (join-left)/(2*extent.x)
            transform.scale3d = scale
        if not isinstance(actor, unreal.StaticMeshActor) and point.x >= join and not attached:
            continue
    elif not folder.endswith(' branch'):
        continue
    row = {'transform':transform,'cls':actor.get_class(),'label':label}
    if isinstance(actor, unreal.StaticMeshActor):
        mesh = actor.static_mesh_component
        row['properties'] = {'mesh':mesh.static_mesh,
            'materials':[mesh.get_material(i) for i in range(mesh.get_num_materials())],
            'collision':mesh.get_collision_profile_name()}
    elif isinstance(actor, unreal.PointLight):
        light = actor.get_component_by_class(unreal.PointLightComponent)
        row['properties'] = {
            'intensity':light.get_editor_property('intensity')*4*pi,
            'radius':light.get_editor_property('attenuation_radius')}
    elif isinstance(actor, unreal.TextRenderActor):
        text = actor.get_component_by_class(unreal.TextRenderComponent)
        row['properties'] = {key:text.get_editor_property(key) for key in
            ('text','world_size','text_render_color','horizontal_alignment','vertical_alignment')}
    elif isinstance(actor, unreal.OrionCorridorPanel):
        row['properties'] = {key:actor.get_editor_property(key) for key in
            ('stripe_material','show_deck_indicator','deck_indicator_text','has_door',
             'has_window','has_double_door','door_type','door_mount','door_label','has_picture','picture_type')}
    else:
        continue
    rows.append(row)

assert levels.load_level('/Game/ThirdPerson/Maps/OrionReadyRoomReview')
start, = (actor.get_actor_transform() for actor in actors.get_all_level_actors()
          if isinstance(actor, unreal.PlayerStart))
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
assert not any(a.get_actor_label() == 'Deck 11 relocated officers mess'
               for a in actors.get_all_level_actors()), 'Start from the pre-relocation core map to rebake'

def spawn(cls,label,transform):
    actor = actors.spawn_actor_from_class(cls,transform.translation,unreal.MathLibrary.quat_rotator(transform.rotation))
    assert actor, label
    actor.set_actor_transform(transform,False,True)
    actor.set_actor_label(label)
    actor.set_folder_path(unreal.Name(base))
    return actor

def copy_cube(label,source,left,right,low,high,y_bounds=None):
    if right-left < 1 or high-low < 1:
        return
    center, extent = source.get_actor_bounds(False)
    y0,y1 = y_bounds or (center.y-extent.y,center.y+extent.y)
    actor = spawn(source.get_class(),label,unreal.Transform(
        location=unreal.Vector((left+right)/2,(y0+y1)/2,(low+high)/2),
        scale=unreal.Vector((right-left)/100,(y1-y0)/100,(high-low)/100)))
    actor.set_folder_path(unreal.Name(portals))
    actor.static_mesh_component.set_static_mesh(source.static_mesh_component.static_mesh)
    actor.static_mesh_component.set_material(0,source.static_mesh_component.get_material(0))
    actor.static_mesh_component.set_collision_profile_name(source.static_mesh_component.get_collision_profile_name())

wall_labels = ('Deck 11 connector port wall','Deck 11 connector starboard wall',
               'Officers mess retained inboard wall','Deck 11 mess cross passage jamb',
               'Deck 11 connector wall between officer doors',
               'Deck 11 connector wall beyond officer doors')
deck_z = -234.1747139
for actor in actors.get_all_level_actors():
    folder = str(actor.get_folder_path())
    if folder == portals:
        continue
    if folder == base:
        if actor.get_actor_label().endswith(('opening side','portal header','outboard section')):
            actor.set_folder_path(unreal.Name(portals))
        else:
            assert actors.destroy_actor(actor)
        continue
    if not isinstance(actor,unreal.StaticMeshActor):
        continue
    if actor.get_editor_property('hidden') and not actor.get_actor_enable_collision():
        continue
    label = actor.get_actor_label()
    c,e = actor.get_actor_bounds(False)
    if label == 'Deck 11 bridge lift landing end wall' and e.y > 500:
        # Keep the outer portion of the lift lobby wall. Open the central spine.
        y0,y1 = c.y-e.y,c.y+e.y
        assert y0 < -295 and y1 > 305
        copy_cube(label+' outboard section',actor,c.x-e.x,c.x+e.x,c.z-e.z,c.z+e.z,(300,y1))
        actor.set_editor_property('hidden',True)
        actor.set_actor_enable_collision(False)
        continue
    if (label in ('Local medbay storage cabinet','Officer cabin entry wall')
            or label.startswith('Deck 11 / Cabin 1120 / BedroomDeskV03 / System map ')):
        if c.x-e.x < 55240 and c.x+e.x > 54760 and 900 < abs(c.y) < 2200:
            if label == 'Local medbay storage cabinet':
                actor.set_actor_location(actor.get_actor_location()+unreal.Vector(500,0,0),False,True)
            else:
                actor.set_editor_property('hidden',True)
                actor.set_actor_enable_collision(False)
            continue
    ops_wall = (label in ('Local medbay side wall','Officer cabin wing outer bulkhead')
                and abs(abs(c.y)-1100) < 15)
    if (label not in wall_labels and not ops_wall) or abs(c.z-deck_z-179)>35:
        continue
    if not ops_wall and not 270 <= abs(c.y) <= 430:
        continue
    low, high = c.z-e.z,c.z+e.z
    left, right = c.x-e.x,c.x+e.x
    cuts = [(max(left, x*100-240),min(right,x*100+240)) for x in ((550,) if ops_wall else routes) if x*100>join
            and left < x*100+240 and right > x*100-240]
    if not cuts:
        continue
    for a,b in cuts:
        copy_cube(label+' portal header',actor,a,b,deck_z+265,high)
    for a,b in zip([left]+[b for _,b in cuts],[a for a,_ in cuts]+[right]):
        copy_cube(label+' opening side',actor,a,b,low,high)
    actor.set_editor_property("hidden",True)
    actor.set_actor_enable_collision(False)

for row in rows:
    actor = spawn(row['cls'],row['label'],row['transform'])
    props = row['properties']
    if isinstance(actor, unreal.StaticMeshActor):
        mesh = actor.static_mesh_component
        mesh.set_static_mesh(props['mesh'])
        for index, material in enumerate(props['materials']):
            mesh.set_material(index,material)
        mesh.set_collision_profile_name(props['collision'])
    elif isinstance(actor, unreal.PointLight):
        light = actor.get_component_by_class(unreal.PointLightComponent)
        light.set_editor_property('intensity_units',unreal.LightUnits.LUMENS)
        light.set_intensity(props['intensity'])
        light.set_attenuation_radius(props['radius'])
        light.set_cast_shadows(False)
    else:
        target = (actor.get_component_by_class(unreal.TextRenderComponent)
                  if isinstance(actor, unreal.TextRenderActor) else actor)
        for key,value in props.items():
            target.set_editor_property(key,value)

# Seal review-only stubs on Deck 11 until their live rooms and lift stops are fitted.
cube = unreal.load_asset('/Engine/BasicShapes/Cube')
matte = unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
def fitted_piece(label, x, y, z, size, material=matte):
    part = spawn(unreal.StaticMeshActor,label,unreal.Transform(
        location=unreal.Vector(x,y,z),scale=unreal.Vector(*size)))
    part.static_mesh_component.set_static_mesh(cube)
    part.static_mesh_component.set_material(0,material)
    part.static_mesh_component.set_collision_profile_name('BlockAll')
    return part

def end_bulkhead(label, x, y, scale_x, scale_y):
    return fitted_piece(label,x,y,deck_z+175,(scale_x,scale_y,3.5))

for x in future_portals:
    for side in (-1,1):
        end_bulkhead('Sealed future deck connection',x*100,side*308,4.8,.16)
end_bulkhead('Aft deck spine closure',-73708,0,.16,6.32)

# Move the authored rooms as assemblies, including their interactive actors.
cabin_moves = {20000:-38000,24000:-34400,32000:-29300,40000:-24700}
mess_delta = unreal.Vector(-102800,0,0)
cabin_folder = 'Orion Deck 11 connector quarters'
scene = actors.get_all_level_actors()
relocated_cabins = moved_mess_parts = 0
for actor in scene:
    label = actor.get_actor_label()
    folder = str(actor.get_folder_path())
    point = actor.get_actor_location()
    if folder == cabin_folder and not label.startswith('Deck 11 connector wall'):
        for old,new in cabin_moves.items():
            if abs(point.x-old)<650:
                if isinstance(actor,unreal.PersonnelSlidingDoor):
                    assert actors.destroy_actor(actor)
                    break
                if label.startswith(('Officer quarters deck ','Officer quarters ceiling ')):
                    actor.set_editor_property('hidden',True)
                    actor.set_actor_enable_collision(False)
                    break
                point.x += new-old
                actor.set_actor_location(point,False,True)
                relocated_cabins += isinstance(actor,unreal.OrionOfficerQuarters)
                break
    elif (label.startswith('Officers mess ') and not label.startswith('Officers mess retained')
            and 56800 <= point.x <= 62000 and point.y <= -399
            and deck_z-40 <= point.z <= deck_z+390):
        # The new inboard wall and entrance replace the old approach geometry.
        if (('annex side wall' in label and abs(point.y+400) < 20)
                or label.endswith(('annex entry wall','annex end wall'))):
            actor.set_editor_property('hidden',True)
            actor.set_actor_enable_collision(False)
        else:
            actor.set_actor_location(point+mess_delta,False,True)
            moved_mess_parts += 1
    elif label == 'Deck 11 Port Common Mess':
        origin = actor.get_actor_transform()
        kept, moved = [], []
        for prop in actor.get_editor_property('furnishings'):
            local = prop.get_editor_property('transform')
            prop_world = unreal.MathLibrary.compose_transforms(local,origin).translation
            target = moved if 56800 <= prop_world.x <= 62000 and -3500 <= prop_world.y <= -400 else kept
            target.append(prop)
        assert moved, 'No officers mess furnishings found'
        actor.set_editor_property('furnishings',kept)
        actor.rebuild_furnishings()
        moved_origin = actor.get_actor_transform()
        moved_origin.translation = moved_origin.translation+mess_delta
        mess = spawn(actor.get_class(),'Deck 11 relocated officers mess',moved_origin)
        mess.set_editor_property('has_monitor',False)
        mess.set_editor_property('furnishings',moved)
        mess.rebuild_furnishings()
        moved_mess_parts += len(moved)
assert relocated_cabins == 8 and moved_mess_parts > 20,(relocated_cabins,moved_mess_parts)

# Shared deck construction covers both cabin rows. Leave the transverse bay open between them.
floor_finish = unreal.load_asset('/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionMezzanineSlate')
for a,b in ((-38700,-33700),(-30100,-24100)):
    for side in (-1,1):
        for left in range(a,b,1000):
            right = min(left+1000,b)
            width = (right-left)/100
            fitted_piece('Officer area shared deck',(left+right)/2,side*900,deck_z-12,
                         (width,12,.24),floor_finish)
            fitted_piece('Officer area shared ceiling',(left+right)/2,side*900,deck_z+359,
                         (width,12,.18),floor_finish)

# Local service branches run above the private heads and the mess serving wall.
pipe = unreal.load_asset('/Game/ScifiInteriorBundle/SciFiInterior2/Meshes/SM_Pipeline_A_4m')
charcoal = unreal.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorCeilingCharcoal')
assert pipe and charcoal
pipe_bounds = pipe.get_bounds()
pipe_along_x = pipe_bounds.box_extent.x >= pipe_bounds.box_extent.y

def service_pipe(x,y,length):
    sx,sy = (length,14) if pipe_along_x else (14,length)
    ext = pipe_bounds.box_extent
    scale = unreal.Vector(sx/(2*ext.x),sy/(2*ext.y),14/(2*ext.z))
    shape = unreal.Transform(rotation=unreal.Rotator(yaw=0 if pipe_along_x else 90),scale=scale)
    shape.translation = unreal.Vector(x,y,deck_z+330)-shape.transform_location(pipe_bounds.origin)
    actor = spawn(unreal.StaticMeshActor,'Room ceiling service pipe',shape)
    component = actor.static_mesh_component
    component.set_static_mesh(pipe)
    for slot in range(component.get_num_materials()):
        component.set_material(slot,charcoal)
    component.set_collision_profile_name('NoCollision')

for index,x in enumerate(cabin_moves.values()):
    for side in (-1,1):
        service_pipe(x,side*(1380 if index == 0 else 1150),300)
for x in range(-45650,-41000,300):
    service_pipe(x,-3350,300)

# Opening-wall Blueprints leave the doorway clear while retaining the actual authored sliding leaves.
room_panels = {}
for side, suffix in ((-1,'Port'),(1,'Starboard')):
    bp = 'BP_OrionCorridorWall_RoomEntry_'+suffix
    cls = unreal.load_class(None,f'/Game/ThirdPerson/OrionWayfinding/Circulation/{bp}.{bp}_C')
    assert cls
    for index, x in enumerate(cabin_moves.values(),1):
        scale = 1
        anchor = x+89
        transform = unreal.Transform(location=unreal.Vector(anchor,side*308,deck_z),scale=unreal.Vector(scale,1,1))
        panel = spawn(cls,'Relocated cabin entry panel',transform)
        panel.set_editor_property('has_door',True)
        panel.set_editor_property('door_mount',unreal.Transform(location=unreal.Vector(-89,0,105),
                                 rotation=unreal.Rotator(),scale=unreal.Vector(1,1,1)))
        panel.set_editor_property('door_label',f"11-{('P' if side < 0 else 'S')}{index:02d}")
        room_panels.setdefault(side,[]).append((anchor-200*scale,anchor+200*scale))
    if side < 0:
        scale = 1
        anchor = -43400+89
        transform = unreal.Transform(location=unreal.Vector(anchor,side*308,deck_z),scale=unreal.Vector(scale,1,1))
        panel = spawn(cls,'Officers mess entry panel',transform)
        panel.set_editor_property('has_door',True)
        panel.set_editor_property('door_mount',unreal.Transform(location=unreal.Vector(-89,0,105),
                                 rotation=unreal.Rotator(),scale=unreal.Vector(1,1,1)))
        panel.set_editor_property('door_label',"OFFICERS' MESS")
        room_panels[side].append((anchor-200*scale,anchor+200*scale))

for actor in actors.get_all_level_actors():
    if str(actor.get_folder_path()) != base or actor.get_actor_label() != 'Matte corridor wall':
        continue
    center,extent = actor.get_actor_bounds(False)
    left,right = center.x-extent.x,center.x+extent.x
    cuts = sorted((max(a,left),min(b,right)) for a,b in room_panels[-1 if center.y < 0 else 1]
                  if a<right and b>left)
    if not cuts:
        continue
    for a,b in zip([left]+[b for _,b in cuts],[a for a,_ in cuts]+[right]):
        copy_cube('Relocated room adjacent wall',actor,a,b,center.z-extent.z,center.z+extent.z)
    assert actors.destroy_actor(actor)

for original in cabin_moves:
    for side in (-1,1):
        end_bulkhead('Sealed former officer berth entrance',original,side*300,1.9,.16)
for x0,x1 in ((-46000,-43600),(-43200,-40800)):
    end_bulkhead('Officers mess inboard wall',(x0+x1)/2,-400,(x1-x0)/100,.18)
for x in (-46000,-40800):
    end_bulkhead('Officers mess end closure',x,-1950,.18,31)
for x in (56800,62000):
    end_bulkhead('Sealed former officers mess entrance',x,-1950,.18,31)
end_bulkhead('Former officers mess inboard closure',59400,-409,52,.18)

def mess_join(label, z, height):
    mesh = spawn(unreal.StaticMeshActor,label,unreal.Transform(
        location=unreal.Vector(-43400,-350,z),scale=unreal.Vector(4,1,height)))
    mesh.static_mesh_component.set_static_mesh(cube)
    mesh.static_mesh_component.set_material(0,matte)
    mesh.static_mesh_component.set_collision_profile_name('BlockAll')
mess_join('Officers mess doorway threshold',deck_z-9,.18)
mess_join('Officers mess doorway overhead',deck_z+307.5,.85)
for x in (-43600,-43200):
    end_bulkhead('Officers mess doorway return',x,-350,.16,1)
unreal.log(f'ORION_OFFICERS_RELOCATED cabins={relocated_cabins} mess_parts={moved_mess_parts}')

dress_walls()
assert levels.save_current_level()
export_layout(start)
unreal.log(f'ORION_LIVE_CROSSOVERS_BAKED routes={len(routes)} actors={len(rows)}')

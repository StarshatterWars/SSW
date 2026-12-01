"""Open and widen both recreation stair exits and close their shaft seams."""
import unreal

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
folder = 'Orion recreation stair repairs'
cube = assets.load_asset('/Engine/BasicShapes/Cube')
steel = assets.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel')
deck = assets.load_asset('/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionMezzanineSlate')
assert cube and steel and deck

signs = 0
for actor in actors.get_all_level_actors():
    label = actor.get_actor_label()
    if label.endswith('observation return') and isinstance(actor, unreal.TextRenderActor):
        actor.set_actor_rotation(unreal.Rotator(yaw=0),False)
        signs += 1
    if str(actor.get_folder_path()) == folder or label.endswith(
            ('upper landing end wall','stairwell end closure',
             'outboard stair lower bulkhead','outboard stair aft bulkhead')) or label in (
            'Forward windows / stair end wall -1', 'Forward windows / stair end wall 1'):
        assert actors.destroy_actor(actor)
        continue
    if isinstance(actor, unreal.StaticMeshActor) and ('inboard corridor wall' in label or
                                                     'inboard corridor cladding' in label):
        center, extent = actor.get_actor_bounds(False)
        start, end = center.x-extent.x, center.x+extent.x
        if 46790 < start < 47015 < end and 2820 < center.z-extent.z < 2850:
            scale = actor.get_actor_scale3d()
            scale.x *= (end-47015)/(end-start)
            position = actor.get_actor_location()
            position.x += (47015-start)/2
            actor.set_actor_scale3d(scale)
            actor.set_actor_location(position,False,False)
    if isinstance(actor, unreal.StaticMeshActor) and 'inboard rooms dividing wall' in label:
        center, extent = actor.get_actor_bounds(False)
        if 46790 < center.x < 46850 and 2820 < center.z-extent.z < 2850:
            low, high = abs(center.y)-extent.y, abs(center.y)+extent.y
            if low < 17205 < high:
                scale = actor.get_actor_scale3d()
                scale.y *= (17205-low)/(high-low)
                position = actor.get_actor_location()
                position.y += ((17205-high)/2) * (1 if center.y > 0 else -1)
                actor.set_actor_scale3d(scale)
                actor.set_actor_location(position,False,False)
assert signs == 2


def part(side, label, x0,x1,y0,y1,z0,z1,material=steel):
    actor = actors.spawn_actor_from_class(unreal.StaticMeshActor,
        unreal.Vector(50*(x0+x1),50*side*(y0+y1),50*(z0+z1)))
    actor.set_actor_label(f'Rec stair {side} {label}')
    actor.set_folder_path(unreal.Name(folder))
    actor.set_actor_scale3d(unreal.Vector(x1-x0,y1-y0,z1-z0))
    component = actor.get_component_by_class(unreal.StaticMeshComponent)
    component.set_static_mesh(cube)
    component.set_material(0,material)
    component.set_collision_profile_name('BlockAll')


def direction_sign(side, title, x, y, z, yaw):
    actor = actors.spawn_actor_from_class(unreal.TextRenderActor,
        unreal.Vector(100*x,100*side*y,100*z),unreal.Rotator(yaw=yaw))
    actor.set_actor_label(f'Rec stair {side} {title}')
    actor.set_folder_path(unreal.Name(folder))
    text = actor.get_component_by_class(unreal.TextRenderComponent)
    text.set_text(title)
    text.set_horizontal_alignment(unreal.HorizTextAligment.EHTA_CENTER)
    text.set_text_render_color(unreal.Color(226,237,243,255))
    text.set_world_size(20)


for side in (-1,1):
    # Add clear floor beyond the old switchback and cap both wall seams.
    part(side,'switchback extension',450.55,452.71,171.90,178.36,23.055,23.275,deck)
    part(side,'extended shaft base',450.48,452.68,171.75,178.58,17.90,18.08,deck)
    part(side,'extended shaft ceiling',450.48,452.72,171.22,179.08,31.66,31.88,deck)
    part(side,'far wall',450.47,450.65,171.75,178.60,18.06,31.68)
    part(side,'inner wall extension',450.50,452.73,171.75,171.94,18.06,31.68)
    part(side,'outer wall seam',450.50,464.02,178.36,178.58,18.06,31.68)
    # At the upper exit the turn opens into the existing corridor at Y 176.75.
    part(side,'upper landing extension',467.98,470.15,171.40,174.50,28.03,28.25,deck)
    part(side,'upper inner wall extension',468.06,470.24,171.22,171.41,28.24,31.67)
    part(side,'upper end wall',470.13,470.31,171.32,174.53,28.24,31.67)
    part(side,'upper landing roof extension',468.10,470.31,171.22,174.55,31.65,31.88,deck)
    # Deck 10 Observation to Deck 9 has two more switchbacks per side.
    part(side,'Observation lower turn extension',621.22,622.31,186.50,192.46,7.11883524,7.33883524,deck)
    part(side,'Observation upper turn extension',633.69,634.78,189.52,195.48,12.59941762,12.81941762,deck)
    part(side,'Observation west bulkhead',621.12,621.30,186.39,195.66,1.82,18.29)
    part(side,'Observation east bulkhead',634.72,634.90,186.39,195.66,4.40,21.66)
    for x0,x1 in ((621.17,622.30),(633.78,634.85)):
        part(side,'Observation inner shaft return',x0,x1,186.38,186.55,4.40,21.65)
        part(side,'Observation outer shaft return',x0,x1,195.46,195.66,4.40,21.65)
        part(side,'Observation shaft roof return',x0,x1,186.38,195.66,21.64,21.86,deck)
    part(side,'Observation west stair skirt',621.18,622.30,186.38,186.55,1.82,4.41)
    part(side,'Observation west stair skirt',621.18,622.30,195.46,195.66,1.82,4.41)
    location = 'PORT' if side < 0 else 'STARBOARD'
    direction_sign(side,f'DECK 10 / FORWARD {location}',632.28,188.,4.67,0)
    direction_sign(side,'AFT / STAIRS TO DECK 9',632.29,188.,4.22,0)
    direction_sign(side,f'DECK 8 / {location} REC CORRIDOR',469.99,173.55,30.58,180)

assert levels.save_current_level()
unreal.log('ORION_REC_STAIR_REPAIRS_SAVED')

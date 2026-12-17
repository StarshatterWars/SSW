"""PIE smoke walk. Run via -ExecutePythonScript in a dedicated editor process.
Each three-point walk starts at its own entrance and waits for streamed fixtures.
The editor exits when the last crossing succeeds or an assertion fails.
"""
import math
import unreal
levels=unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
editor=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem)
assert levels.load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
actors=unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
carrier=unreal.load_class(None,'/Game/Models/Orion/BP_Orion.BP_Orion_C')
assert actors.spawn_actor_from_class(carrier,unreal.Vector(540000,0,5000))
unreal.EditorPythonScripting.set_keep_python_script_alive(True)
levels.editor_request_begin_play()
stations = [(x, side*y, z) for side in (-1,1) for x,y,z in
            [(-709,22,197),(-693,22,197),(22,11,145.45),(56,11,145.45)]]
route = [(x,2000,10900) for x in (-56250,-55800,-55350,-55350,-55800,-56250)] + [(100*x,100*(y+d),100*z) for x,y,z in stations for d in (-2.25,0,2.25)]
state={'index':0,'started':False,'time':0.}
def end():
    unreal.unregister_slate_post_tick_callback(handle)
    levels.editor_request_end_play()
    unreal.SystemLibrary.quit_editor()
def tick(dt):
    try:
        world=editor.get_game_world()
        if not world:
            return
        pawn=unreal.GameplayStatics.get_player_pawn(world,0)
        if not pawn:
            return
        mover=pawn.get_component_by_class(unreal.CharacterMovementComponent)
        assert mover
        if not state['started']:
            ship,=unreal.GameplayStatics.get_all_actors_of_class(world,carrier)
            part,=(c for c in ship.get_components_by_class(unreal.SceneComponent) if c.get_name()=='LaunchBayPresentation')
            part.set_world_scale3d(unreal.Vector(1,1,1))
            state['frame']=part.get_world_transform()

            unreal.GameplayStatics.set_global_time_dilation(world,1.65)
            mover.set_editor_property('max_walk_speed',235.)
            state['started']=True
        dt=min(dt,.075)
        state['time']+=dt
        i=state['index']
        x,y,z=route[i]
        if i%3==0 and not state.get("placed"):
            mover.stop_movement_immediately()
            assert pawn.set_actor_location(state['frame'].transform_location(unreal.Vector(x,y,z+100)),False,True)
            state["placed"]=True
            return
        if i%3==0 and state["time"]<2:
            return
        if i%3==0:
            centre=(-55800,2000,10900) if i<6 else tuple(100*q for q in stations[i//3-2])
            expected=146 if i<6 else 18
            ready=0
            for room in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.OrionOfficerQuarters):
                delta=state["frame"].inverse_transform_location(room.get_actor_location())-unreal.Vector(*centre)
                if delta.length()>2:continue
                target=room
                for c in room.get_components_by_class(unreal.StaticMeshComponent):
                    if c.get_editor_property("static_mesh"):
                        ready+=c.get_instance_count() if isinstance(c,unreal.InstancedStaticMeshComponent) else 1
            assert state["time"]<45,(centre,ready,expected)
            if ready<expected:return
            staff = [person for person in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.NpcPilotCharacter)
                     if person.get_attach_parent_actor()==target]
            assert len(staff)<=1, (centre,staff)
            if not staff:return
            driver = next(c for c in staff[0].get_components_by_class(unreal.SkeletalMeshComponent)
                          if c.get_name()=='OrionLocomotionDriver')
            assert driver.is_playing(), (centre,driver)
            unreal.log(f"ORION_NPC_ACTIVE {centre} {staff[0].get_name()}")
            unreal.log(f"ORION_BANK_LOADED {centre} {ready}")
        loc=state['frame'].inverse_transform_location(pawn.get_actor_location())
        dx,dy=x-loc.x,y-loc.y
        distance=math.hypot(dx,dy)
        if distance < 24 and abs(loc.z-z-96) < 48:
            unreal.log(f'ORION_WATCH_WAYPOINT {i+1}/{len(route)} {loc}')
            if i%3==2:
                state['placed']=False
            if i+1==len(route):
                unreal.log('ORION_WATCH_AISLES_PASSED')
                end()
                return
            state['index']+=1
            state['time']=0.
            return
        assert state['time']<14, (i,loc,(x,y,z),mover.get_editor_property('movement_mode'))
        if distance>1:
            strength=min(1., max(.25,distance/98))
            pawn.add_movement_input(state['frame'].transform_direction(unreal.Vector(dx/distance,dy/distance,0)),strength,True)
    except Exception:
        import traceback
        unreal.log_error(traceback.format_exc())
        end()
handle=unreal.register_slate_post_tick_callback(tick)

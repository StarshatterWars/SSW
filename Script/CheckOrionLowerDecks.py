"""Check cooked-style simple pawn traces against each imported extension in an isolated editor world."""
import unreal as u,json
from pathlib import Path
root=Path(u.Paths.project_dir())
assert u.get_editor_subsystem(u.LevelEditorSubsystem).load_level('/Engine/Maps/Entry')
actors=u.get_editor_subsystem(u.EditorActorSubsystem)
world=u.get_editor_subsystem(u.UnrealEditorSubsystem).get_editor_world()
V=u.Vector
for deck in (12,13):
    mesh=u.load_asset(f'/Game/Models/Orion/Decks/SM_OrionD{deck}HullExtension')
    tris=json.loads((root/f'Saved/Automation/OrionD{deck}Faces.json').read_text())
    offset=V(0,0,300000)
    editor=u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
    for i in range(mesh.get_num_sections(0)):
        v,idx,*_=u.ProceduralMeshLibrary.get_section_from_static_mesh(mesh,0,i)
        u.log('HEAD_CHECK section '+str((i,len(idx),v[0].to_tuple(),editor.is_section_collision_enabled(mesh,0,i) if editor else 'trace verification')))
    actor=actors.spawn_actor_from_class(u.StaticMeshActor,offset,transient=True)
    assert actor, "No isolated editor world for deck traces"
    try:
        part=actor.static_mesh_component
        part.set_static_mesh(mesh)
        u.log('HEAD_CHECK flag '+str(mesh.get_editor_property('body_setup').get_editor_property('collision_trace_flag')))
        part.set_collision_profile_name('BlockAll')
        response=part.get_collision_response_to_channel(u.CollisionChannel.ECC_PAWN)
        assert 'BLOCK' in str(response).upper(),response
        def hit(x,y,z):
            start=offset+V(x,y,z+50)
            return bool(u.SystemLibrary.line_trace_single(world,start,start-V(0,0,70),u.TraceTypeQuery.ECC_VISIBILITY,False,[],u.DrawDebugTrace.NONE,True))
        u.log('HEAD_CHECK bounds '+str(actor.get_actor_bounds(True)))
        control=actors.spawn_actor_from_class(u.StaticMeshActor,offset,transient=True)
        assert control
        try:
            control.static_mesh_component.set_static_mesh(u.load_asset('/Engine/BasicShapes/Cube'))
            control.static_mesh_component.set_collision_profile_name('BlockAll')
            assert hit(0,0,50),'control cube missed'
        finally:actors.destroy_actor(control)
        fails=[]
        for a,b,c in tris:
            pt=[sum(q)/3 for q in zip(a,b,c)]
            if not hit(*pt):fails.append(pt)
        u.log(f'HEAD_CHECK D{deck} floor {len(tris)-len(fails)}/{len(tris)} misses {fails[:3]}')
        for x,y in [(11600,4400),(11600,-4400),(69000,3183),(69000,-6366),(81000,0),(-40000,0)]:
            assert not hit(x,y,tris[0][0][2]),(deck,x,y)
        if deck==12:
            for side in (-1,1):
                for x,y in [(69275,9440),(69700,9280),(69700,9600)]:
                    assert not hit(x,y*side,tris[0][0][2])
        if fails:
            a=offset+V(*fails[0])
            u.log('HEAD_CHECK complex '+str(bool(u.SystemLibrary.line_trace_single(world,a+V(0,0,100),a-V(0,0,100),u.TraceTypeQuery.ECC_VISIBILITY,True,[],u.DrawDebugTrace.NONE,True))))
        assert not fails
    finally:actors.destroy_actor(actor)

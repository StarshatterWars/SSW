"""Correct the reflected cube instances in the port service wing, leaving transforms of non-cubes unchanged."""
import unreal as u
layout=u.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
groups=list(layout.get_editor_property('mesh_groups'))
total=0
for group in groups:
    mesh=group.get_editor_property('mesh')
    if not mesh or mesh.get_path_name()!='/Engine/BasicShapes/Cube.Cube':continue
    transforms=list(group.get_editor_property('transforms'))
    changed=False
    for t in transforms:
        v=t.translation
        scale=t.scale3d
        if 55000<=v.x<=66300 and -13400<=v.y<=-11800 and -2040<v.z<-1680 and scale.y<0:
            t.scale3d=u.Vector(scale.x,-scale.y,scale.z)
            changed=True
            total+=1
    if changed:group.set_editor_property('transforms',transforms)
if total:
    layout.set_editor_property('mesh_groups',groups)
    assert u.get_editor_subsystem(u.EditorAssetSubsystem).save_loaded_asset(layout,False)
u.log('FixedPortSurfaces '+str(total))

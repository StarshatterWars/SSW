"""Increase the thickness of 16 cm Orion sliding door pockets to 18 cm.
Pass -FitHatchPockets to update the native layout. Larger bays are unchanged.
"""
from collections import defaultdict
import unreal as u
layout=u.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
write='-FitHatchPockets' in u.SystemLibrary.get_command_line()
V=u.Vector
samples=defaultdict(list)
for door in layout.get_editor_property('crew_bulkhead_doors'):
    # Right leaf sweeps from the 87 cm jamb to the 265 cm tail.
    for x in (99,140,180,220,256):
        p=door.transform_location(V(x,0,0))
        samples[int(p.z//200)].append((p,door.rotation.rotator().yaw))
groups=list(layout.get_editor_property('mesh_groups'))
changed=0
for group in groups:
    mesh=group.get_editor_property('mesh')
    if not mesh or mesh.get_name() not in ('Cube','SM_OrionCorridorWall_RecessedStripe'):
        continue
    bounds=mesh.get_bounds()
    mounts=list(group.get_editor_property('transforms'))
    dirty=False
    for i,t in enumerate(mounts):
        half=bounds.box_extent*t.scale3d
        nx=abs(half.x)<abs(half.y)
        thin=abs(half.x if nx else half.y)
        if abs(thin-8)>.02 or abs(half.z)<78:continue
        center=t.transform_location(bounds.origin)
        for point,yaw in samples[int(center.z//200)]:
            if abs(center.z-point.z)>abs(half.z):continue
            normal=abs((yaw-t.rotation.rotator().yaw)%180-90)
            if (normal<1)!=nx:continue
            local=t.inverse_transform_location(point)-bounds.origin
            offsets=local*t.scale3d
            if abs(offsets.x if nx else offsets.y)>.25:continue
            if abs(offsets.y if nx else offsets.x)>abs(half.y if nx else half.x):continue
            t.scale3d=t.scale3d*(V(1.125,1,1) if nx else V(1,1.125,1))
            t.translation=t.translation+(center-t.transform_location(bounds.origin))
            assert (t.transform_location(bounds.origin)-center).length()<.05
            mounts[i]=t
            changed+=1
            dirty=True
            break
    if dirty:
        group.set_editor_property('transforms',mounts)
if changed and write:
    layout.set_editor_property('mesh_groups',groups)
    assert u.EditorAssetLibrary.save_loaded_asset(layout,False)
u.log(f'ORION_POCKETS changed={changed} write={write}')

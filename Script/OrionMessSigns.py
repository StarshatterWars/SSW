"""Mount local compartment and hygiene signs on the baked mess partitions."""
from pathlib import Path
import json,unreal as u
root=Path(u.Paths.project_dir())
decks=json.loads((root/'ArtSource/Assets/Orion/Wayfinding/DeckPlans/OrionRoomIndex.json').read_text(encoding='utf8'))['decks']
layout=u.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
signs=list(layout.get_editor_property('interior_signs'))
mounts=[]
for i in (9,10,11):
 for room in decks[str(i)]['rooms']:
    if not room.get('galley'):continue
    side=room['side']
    cx=(room['bounds'][0]+room['bounds'][2])*50
    width,y0,partition={9:(890,400,763),10:(1140,350,714),11:(434,830,636)}[i]
    z=decks[str(i)]['floor_z_cm']
    def sign(text,x,y,h,size,facing=1):
        tr=u.Transform(location=u.Vector(cx+side*x,side*(y0+y),z+h),rotation=u.Rotator(yaw=-90*side*facing))
        item=u.OrionInteriorSign()
        item.set_editor_property('text',text)
        item.set_editor_property('size',size)
        item.set_editor_property('transform',tr)
        mounts.append(item)
    code=room['code']
    sign(('OFFICERS MESS' if i==10 else 'ENLISTED MESS')+'   /   '+code,0,partition-10,270,12)
    sign('TCS ORION   /   SERVING LINE',0,partition-10,222,10)
    sign('GALLEY\nCREW ONLY',width-72,partition-10,253,11)
    sign('TRAY RETURN',-215,partition-10,157,9)
    sign('WASH HANDS',213,partition-10,150,9)
    for x in ((-240,0,240) if i==11 else (-665,410,665)):
        facing=1 if i!=11 and x==410 else -1
        y=-350 if i==11 else (partition-53 if x==410 else 12)
        sign('DRINKS',x,y-facing*34,144,8,facing)
old=[m.get_editor_property('transform').translation for m in mounts]
signs=[s for s in signs if not any((s.get_editor_property('transform').translation-v).length()<.1 for v in old)]
mounts=[m for m in mounts if str(m.get_editor_property('text'))!='DRINKS']
assert len(mounts)==65
layout.set_editor_property('interior_signs',signs+mounts)
assert u.get_editor_subsystem(u.EditorAssetSubsystem).save_loaded_asset(layout,False)
u.log('MessSigns '+str(len(mounts)))

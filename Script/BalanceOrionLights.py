"""Place local streamed room lights from surveyed boundaries. Keep emergency and stage fixtures."""
import unreal as u,json,math
from pathlib import Path
root=Path(u.Paths.project_dir())
src=root/'ArtSource/Assets/Orion/Wayfinding/DeckPlans'
decks=json.loads((src/'OrionRoomIndex.json').read_text(encoding='utf8'))['decks']
layout=u.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
original=list(layout.get_editor_property('lights'))
replace=set()
extra=[]
def place(x,y,z,flux,radius):
    light=u.OrionLaunchLight()
    light.set_editor_properties(dict(position=u.Vector(x,y,z),intensity=flux,radius=radius))
    extra.append(light)
for i in range(6,15):
    deck=decks[str(i)]
    z=deck['floor_z_cm']
    existing=[]
    for j,light in enumerate(original):
        v=light.get_editor_property('position')
        if not light.get_editor_property('alert_light') and z+225<v.z<z+365:
            existing.append((j,v.x,v.y,light.get_editor_property('intensity')))
    start=len(extra)
    for room in deck['rooms']:
        if not room.get('bounds') or room['name'] in ('Orion Officers Club','Port Rec Deck','Starboard Rec Deck'):continue
        a,b,c,d=[x*100 for x in room['bounds']]
        if c-a>2500 or d-b>1600:continue
        cx,cy=(a+c)*.5,(b+d)*.5
        inside=[j for j,x,y,f in existing if a+5<x<c-5 and b+5<y<d-5 and 0<f<5000]
        dining=room.get('galley') or room['name'].endswith(' Squadron Bar')
        if not dining and (globals().get('DINING_ONLY') or len(inside)>4):continue
        replace.update(inside)
        soft=any(word in room['name'].lower() for word in ('quiet','berths','quarters','bar','lounge'))
        flux=580 if soft else 890
        if room.get('galley'):
            side=room['side']
            start_y={9:400,10:350,11:830}[i]
            serve={9:763,10:714,11:636}[i]
            for x in (-1,1):
                place(cx+x*(208 if i==11 else 394),side*(start_y+(65 if i==11 else 270)),z+278,930,770)
            if i!=11:
                for sign in (-1,1):
                    edge=sign*(665 if i==9 else 884)
                    place(cx+edge,side*(start_y+185),z+246,620,575)
                    place(cx+edge,side*(start_y+serve+111),z+263,800,525)
            place(cx,side*(start_y+serve-178),z+252,690,490)
            place(cx,side*(start_y+serve+144),z+269,880,520)
        elif room['name'].endswith(' Squadron Bar'):
            place(cx+room['side']*231,room['side']*1160,z+244,560,615)
            for sign in (-1,1):
                place(cx+sign*425,cy,z+276,695,775)
        else:
            for sign in (-1,1):
                place(cx+sign*(c-a)*.235,cy,z+276,flux,min(900,max(610,(c-a)*.44)))
    u.log(f'RoomLighting {i} {len(extra)-start} sources')
lights=[v for j,v in enumerate(original) if j not in replace]+extra
u.log(f'LightBalance {len(original)} old {len(replace)} replaced {len(lights)} final')
if globals().get('APPLY',False):
    layout.set_editor_property('lights',lights)
    assert u.get_editor_subsystem(u.EditorAssetSubsystem).save_loaded_asset(layout,False)

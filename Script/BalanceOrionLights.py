"""Place local streamed room lights from surveyed boundaries. Keep emergency and stage fixtures."""
import unreal as u,json,math
from pathlib import Path
root=Path(u.Paths.project_dir())
src=root/'ArtSource/Assets/Orion/Wayfinding/DeckPlans'
decks=json.loads((src/'OrionRoomIndex.json').read_text(encoding='utf8'))['decks']
layout=u.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
original=list(layout.get_editor_property('lights'))
# The lower service rooms use three short-range pools across the beam.
# Limit the maintenance pass to these rooms, leaving other decks untouched.
lower_only = '-LowerServiceLights' in u.SystemLibrary.get_command_line()
verify = '-VerifyServiceLights' in u.SystemLibrary.get_command_line()
panels = {}
replace=set()
extra=[]
def place(x,y,z,flux,radius):
    light=u.OrionLaunchLight()
    light.set_editor_properties(dict(position=u.Vector(x,y,z),intensity=flux,radius=radius))
    extra.append(light)
for i in range(6,15):
    if (lower_only or verify) and i not in (6,7,12,13,14):continue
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
        service = i >= 12 or (i in (6,7) and room['name'] in ('Service stores','Supply stores'))
        if (lower_only or verify) and not service:
            continue
        if service and not globals().get('DINING_ONLY'):
            # Only own the previous pair and the replacement trio. Preserve other
            # fixtures, including alarms and larger bay lights sharing this deck.
            width = c-a
            assert (width,d-b) in ((1600,1000),(2200,1000),(1800,1200)), room['code']
            # Keep the end panels inboard of the Deck 7 service partitions.
            span = 450 if i == 7 else width*.32
            for j,x,y,f in existing:
                offset = abs(x-cx)
                height=original[j].get_editor_property('position').z-z
                if abs(y-cy) >= 1:continue
                if i==13 and ((abs(height-272)<1 and f==679) or (abs(height-228)<1 and f==4200)):
                    replace.add(j)
                elif abs(height-276)<1 and ((abs(offset-width*.235)<1 and f==890) or (offset<1 and f==10500) or (abs(offset-span)<1 and (f==13500 or (i==13 and f==9800)))):
                    replace.add(j)
            if i==13:
                for offset in range(-900,901,300):
                    place(cx+offset,cy,z+272,679,1000)
            for column in (-1,0,1):
                x = cx+column*span
                if i==13:
                    place(cx+column*795,cy,z+228,4200,1000)
                else:
                    place(x,cy,z+276,13500 if column else 10500,760 if width>=1800 else 655)
                panels.setdefault((i,room['side'],int(cx//10000)),[]).append((x,cy,z))
            continue
        inside=[j for j,x,y,f in existing if a+5<x<c-5 and b+5<y<d-5 and 0<f<=11200]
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

# Group the non-colliding housings and diffusers locally for visibility culling.
groups = list(layout.get_editor_property('mesh_groups'))
if panels:
    cube = u.load_asset('/Engine/BasicShapes/Cube')
    trim = u.load_asset('/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorCeilingCharcoal')
    lens = u.load_asset('/Game/Models/Orion/Corridors/M_OrionCeilingLens_Emissive')
    assert cube and trim and lens
    generated = []
    def panel_key(t):
        return tuple(round(n,2) for n in (*t.translation.to_tuple(),*t.scale3d.to_tuple()))
    def group_key(g):
        if g.get_editor_property('mesh') != cube or g.get_editor_property('walk_collision'):
            return None
        materials = list(g.get_editor_property('materials'))
        if materials not in ([trim],[lens]):
            return None
        return (materials[0].get_path_name(),tuple(panel_key(t) for t in g.get_editor_property('transforms')))
    for points in panels.values():
        for material,height,scale in ((trim,326,(3.25,.64,.16)),(lens,316,(3.02,.43,.04))):
            group = u.OrionLaunchMeshGroup()
            transforms = [u.Transform(location=u.Vector(x,y,z+height),scale=u.Vector(*scale)) for x,y,z in points]
            group.set_editor_properties(dict(mesh=cube,materials=[material],transforms=transforms,
                                             chase_row=-1,walk_collision=False))
            generated.append(group)
    keys = {group_key(g) for g in generated}
    retained = [g for g in groups if group_key(g) not in keys]
    if verify:
        assert len(groups)-len(retained)==len(generated) and all(
            sum(group_key(g)==k for g in groups)==1 for k in keys)
        def signature(light):
            return (*[round(v,1) for v in light.get_editor_property('position').to_tuple()],
                    light.get_editor_property('intensity'),light.get_editor_property('radius'))
        assert len(extra)==192 and sorted(signature(original[j]) for j in replace)==sorted(map(signature,extra))
        u.log('LOWER_SERVICE_VERIFIED 50 rooms, 192 lights with ceiling panels')
    groups = retained + generated
# Bring existing room fixtures up to working levels without changing global exposure.
# Emergency lights and stage lighting remain independent. Cabin switches still
# own the final on/off state. Legacy Deck 11 plans use door-local footprints.
def balance_rooms():
    audit = {}
    primary = set()
    for number,deck in decks.items():
        z = deck['floor_z_cm']
        candidates = []
        for light in lights:
            p = light.get_editor_property('position')
            if light.get_editor_property('alert_light') or not 180 < p.z-z < 400:
                continue
            if int(number) <= 3:
                # Upper command decks have fixture surveys but no room polygons.
                if light.get_editor_property('intensity') in (530,1660,2650,3200):
                    light.set_editor_property('intensity',8500)
                continue
            candidates.append((p.x,p.y,light))
        for room in deck['rooms']:
            name = room['name'].lower()
            if room.get('bounds'):
                a,b,c,d = [v*100 for v in room['bounds']]
            else:
                x,y = room['door']
                cy = (y + room['side']*4)*100
                a,b,c,d = x*100-400,cy-400,x*100+400,cy+400
            cx,cy = (a+c)/2,(b+d)/2
            local = [l for x,y,l in candidates if a<x<c and b<y<d]
            soft = any(w in name for w in ('berth','quiet','quarters','bar','lounge','club'))
            # Three previously unlit footprints. The stage gets a soft house
            # light rather than a change to the music-driven rig.
            if not local:
                assert name in ('gropos obstacle course','orion officers club'),room['code']
                for y in (cy-(d-b)*.24,cy+(d-b)*.24):
                    fill = u.OrionLaunchLight()
                    fill.set_editor_properties(dict(position=u.Vector(cx,y,z+278),
                        intensity=3200 if soft else 11500,radius=655 if soft else 900))
                    lights.append(fill)
                    local.append(fill)
            if number == '5' and len(local)==1 and c-a>=1700:
                # The single central lamp cannot reach both ends of an 18 m room.
                for x in (cx-560,cx+560):
                    fill = u.OrionLaunchLight()
                    fill.set_editor_properties(dict(position=u.Vector(x,cy,z+276),intensity=11200,radius=760))
                    lights.append(fill)
                    local.append(fill)
            for item in local:
                if id(item) in primary:
                    continue
                primary.add(id(item))
                f = item.get_editor_property('intensity')
                # Open MWR bays extend beyond cabin-scale lamps. Retain the
                # existing fixture count, cinema and performance light programs.
                if number in ('8','9') and name in ('card casino','fleet bar','billiards','games arcade','crew lounge'):
                    wide = c-a > 2500
                    target = 11900 if wide else 8200
                    item.set_editor_property('intensity',max(f,target))
                    if wide:
                        item.set_editor_property('radius',max(item.get_editor_property('radius'),1510))
                    continue
                if f>=5000 or name=='orion officers club' or (number=='13' and f in (4200,679)):
                    continue
                if 'cinema' in name:
                    target = 2900
                elif 'airlock' in name:
                    target = 5300
                elif room.get('galley') or len(local)>4:
                    target = 5500 if not soft else 3600
                elif soft:
                    target = 5900
                else:
                    target = 11200 if len(local)<=3 else 8500
                item.set_editor_property('intensity',max(f,target))
            audit[room['code']] = dict(name=room['name'],floor_cm=z,
                fixtures=[dict(position_cm=[round(v,2) for v in l.get_editor_property('position').to_tuple()],
                               lumens=l.get_editor_property('intensity'),radius_cm=l.get_editor_property('radius'))
                          for l in local])
    assert len(audit)==sum(len(v['rooms']) for v in decks.values())
    return audit

if not globals().get('DINING_ONLY') and (verify or lower_only or globals().get('APPLY')):
    before = [(l.get_editor_property('intensity'),l.get_editor_property('radius')) for l in lights]
    audit = balance_rooms()
    report = src/'OrionRoomLights.json'
    if verify:
        assert before==[(l.get_editor_property('intensity'),l.get_editor_property('radius')) for l in lights]
        assert json.loads(report.read_text(encoding='utf-8'))==audit
    else:
        report.write_text(json.dumps(audit,indent=2,ensure_ascii=False)+'\n',encoding='utf-8')
    u.log(f'ORION_ROOMS_LIT {len(audit)} surveyed rooms. Total layout fixtures {len(lights)}')
if not verify and (globals().get('APPLY',False) or lower_only):
    layout.set_editor_property('lights',lights)
    if panels:
        layout.set_editor_property('mesh_groups',groups)
    assert u.get_editor_subsystem(u.EditorAssetSubsystem).save_loaded_asset(layout,False)

"""Install four companion rooms around each existing arcade without altering its cabinets."""
import unreal as u,json,math,collections
from pathlib import Path
root=Path(u.Paths.project_dir())
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
layout=assets.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
D=json.loads((root/'ArtSource/Assets/Orion/Wayfinding/DeckPlans/OrionRoomIndex.json').read_text(encoding='utf8'))['decks']
folder='/Game/Models/Orion/LaunchBay/InteriorSections/'
pack='/Game/PoolArcadeAndBar/Meshes/SM_'
common='/Game/Models/Orion/CommonRooms/'
steel=assets.load_asset('/Game/Models/Orion/Corridors/M_OrionCeilingPipe_BrushedSteel')
navy=assets.load_asset(common+'M_OrionVendingNavy')
cyan=assets.load_asset(common+'M_OrionVendingStatusCyan')
cube='/Engine/BasicShapes/Cube'
book='/Game/ThirdPerson/OrionRecreation/SM_OrionMWRHandbook'
if not assets.does_asset_exist(book):
    # Fitted wall plate with a simple visibility hit surface for standard interaction.
    plate=assets.duplicate_asset(cube,book)
    assert plate
    plate.set_material(0,navy)
    assert assets.save_loaded_asset(plate,False)
report=[]
lights=list(layout.get_editor_property('lights'))
signs=list(layout.get_editor_property('interior_signs'))

newlights=[]
newsigns=[]
pending=[]
def put(model,x,y,w,d,h,yaw=0,z=0,mat=None):
    path=model if model.startswith('/') else pack+model
    mesh=u.load_asset(path)
    assert mesh,path
    b=mesh.get_bounds()
    e=b.box_extent
    tr=u.Transform(rotation=u.Rotator(yaw=yaw),scale=u.Vector(w/(2*e.x),d/(2*e.y),h/(2*e.z) if e.z>.001 else 1))
    tr.translation=u.Vector(x,side*y,z+h/2)-tr.transform_location(b.origin)
    f=u.OrionQuarterProp()
    f.set_editor_properties(dict(mesh=mesh,transform=tr,collision=h>=30))
    if mat:f.set_editor_property('materials',[mat]*len(mesh.get_editor_property('static_materials')))
    items.append(f)
def counter(x,y,width):
    put(cube,x,y,width,75,91,mat=navy)
    put(cube,x,y,width+8,84,7,z=91,mat=steel)
    for dx in range(-int(width/2)+66,int(width/2)-44,106):
        put('/Game/Models/Orion/RoomEquipment/SM_OrionWatchMug',x+dx,y-24,12,10,12,z=98)
    put(cube,x,y-38,width-16,1.5,3,z=79,mat=cyan)
def booth(x,y):
    put(common+'SM_OrionLoungeTable',x,y,165,84,69)
    for dx in (-45,45):put('/Game/Models/Orion/RoomEquipment/SM_OrionWatchMug',x+dx,y,12,10,12,z=69)
    for s in (-1,1):
        for dx in (-48,48):put('Chair',x+dx,y+s*92,55,56,102,-90*s*side)
def cabinet(x,y):
    put(cube,x,y+22,286,8,228,mat=navy)
    put(cube,x,y,286,52,93,mat=navy)
    for dx in (-140,140):put(cube,x+dx,y,6,52,139,z=93,mat=steel)
    for level in range(4):
        h=93+45*level
        put(cube,x,y,282,54,4,z=h,mat=steel)
        if level==3:break
        put(cube,x,y+15,274,3,3,z=h+38,mat=cyan)
        for j in range(10):
            put('/Game/Models/Orion/Quarters/SM_OrionCabinBottle',x-117+26*j,y-6,10,10,24+5*((j+level)%3),z=h+4)
def drinks(x,y):
    put(common+'SM_OrionCoffeeStation',x,y,69,98,176,90*side)
    put(common+'SM_OrionHotSign',x,y+18,5.5,92,57,90*side,175)
    put(common+'SM_OrionVendingDrinks',x+165,y,92,72,192,0)
    put(common+'SM_OrionWasteBin',x+274,y,52,52,82,90*side)
# The MWR chair faces local +Y. The lounge chair faces +X.
def verify_seats(items,name):
    targets=[]
    seats=[]
    for prop in items:
        model=prop.get_editor_property('mesh')
        mesh=model.get_name()
        t=prop.get_editor_property('transform')
        point=t.transform_location(model.get_bounds().origin)
        if mesh in ('SM_OrionLoungeTable','SM_Poker_Table','SM_GameTable'):
            targets.append((point,mesh))
        elif mesh=='SM_Chair':
            axis=u.Vector(0,1,0) if '/OrionRecreation/' in model.get_path_name() else u.Vector(1,0,0)
            forward=t.transform_location(axis)-t.translation
            seats.append((point,forward))
    for a,forward in seats:
        if name=='Fleet bar' and a.y*side>0:
            dx,dy=0,side*111
        else:
            center,kind=min(targets,key=lambda z:math.hypot(a.x-z[0].x,a.y-z[0].y))
            dx,dy=center.x-a.x,center.y-a.y
            if kind=='SM_OrionLoungeTable':
                assert abs(dx)<82.6
                dx=0
        alignment=(forward.x*dx+forward.y*dy)/(math.hypot(dx,dy)*math.hypot(forward.x,forward.y))
        assert alignment>.999,(a,forward,dx,dy)
    u.log('MWRSeats '+str((deck,side,name,len(seats))))
def cards(x,y):
    if x==-482 and y==354:
        put('/Game/ThirdPerson/OrionRecreation/SM_GameTable',x,y,182,182,79)
    else:put('Poker_Table',x,y,182,182,79)
    for n in range(6):
        a=math.radians(n*60)
        dx,dy=math.cos(a),math.sin(a)
        put('/Game/ThirdPerson/OrionRecreation/SM_Chair',x+132*dx,y+132*dy,55,56,104,90+side*n*60)
        put('Poker_Chip_Stack_0'+str(1 if n%2 else 3),x+55*dx,y+55*dy,8,8,6,z=79)
    for i,name in enumerate(('Ace','Queen','Back','Back')):
        put('/Engine/BasicShapes/Plane',x-14+i*9,y,6.3,8.8,.01,0,79.4,assets.load_asset('/Game/ThirdPerson/OrionRecreation/M_Card'+name))
for deck,height in ((8,7),(9,4)):
 for side,lane in ((-1,'N1'),(1,'P1')):
    obj=assets.load_asset(folder+f'DA_OrionRooms_P9_{lane}_P{height}')
    group=list(obj.get_editor_property('rooms'))
    cls=next(p.get_editor_property('room_class') for p in group if 'RecLounge' in p.get_editor_property('room_class').get_name())
    for r in D[str(deck)]['rooms']:
        if r.get('source')!='OrionRecreation' or r['side']!=side:continue
        name=r['name']
        x=r['door'][0]*100
        z=D[str(deck)]['floor_z_cm']
        origin=u.Vector(x,18700*side,z)
        for sx in (-910,910):
            for sy in (-345,410):
                lamp=u.OrionLaunchLight()
                lamp.set_editor_properties(dict(position=origin+u.Vector(sx,side*sy,340),intensity=2130,radius=1250))
                newlights.append(lamp)
        item=u.OrionInteriorSign()
        item.set_editor_properties(dict(transform=u.Transform(location=origin+u.Vector(0,-side*818,306),rotation=u.Rotator(yaw=-90*side)),text='REC   /   '+name.upper(),size=19))
        newsigns.append(item)
        guide=u.OrionInteriorSign()
        guide.set_editor_properties(dict(transform=u.Transform(location=origin+u.Vector(252,-side*834,147),rotation=u.Rotator(yaw=-90*side)),text='HOW TO PLAY',size=12))
        newsigns.append(guide)
        items=[]
        put('/Game/Models/Orion/LaunchBay/Briefing/SM_OrionBriefingWallPanel',252,-825,153,10,83,180 if side>0 else 0,z=105)
        put(book,252,-831,132,3,56,z=119,mat=navy)
        if name=='Games arcade':
            arcade=next(p for p in group if p.get_editor_property('room_class')==cls and abs(p.get_editor_property('transform').translation.x-x)<400)
            parent=arcade.get_editor_property('transform')
            props=list(arcade.get_editor_property('furnishings'))
            touched=0
            for prop in props:
                mesh=prop.get_editor_property('mesh')
                if mesh.get_name() not in ('SM_Arcade_Machine','SM_Pinball_Machine'):continue
                tr=prop.get_editor_property('transform')
                center=tr.transform_location(mesh.get_bounds().origin)
                tr.rotation=u.Rotator(yaw=-90*side-parent.rotation.rotator().yaw).quaternion()
                tr.translation+=center-tr.transform_location(mesh.get_bounds().origin)
                prop.set_editor_property('transform',tr)
                touched+=1
            assert touched==8,touched
            props=[v for v in props if v.get_editor_property('mesh').get_name()!='SM_OrionMWRHandbook' and not
                   (v.get_editor_property('mesh').get_name()=='SM_OrionBriefingWallPanel' and
                    (parent.transform_location(v.get_editor_property('transform').transform_location(v.get_editor_property('mesh').get_bounds().origin))-
                     (origin+u.Vector(252,-825*side,146.5))).length()<2)]
            for guide_prop in items:
                pos=guide_prop.get_editor_property('transform')
                pos.translation=parent.inverse_transform_location(origin+pos.translation)
                pos.rotation=u.Rotator(yaw=pos.rotation.rotator().yaw-parent.rotation.rotator().yaw).quaternion()
                guide_prop.set_editor_property('transform',pos)
            arcade.set_editor_property('furnishings',props+items)
            continue
        group=[p for p in group if (p.get_editor_property('transform').translation-origin).length()>.1]
        portraits=['Courageous','Falcon','Thunderbolt','Devastator']
        if side<0:portraits.reverse()
        for j,by in enumerate((-512,-184,184,512)):
            art=assets.load_asset('/Game/ThirdPerson/OrionFleetPortraits/M_FleetPortrait_'+portraits[j])
            assert art
            put(cube,1578,by,9,292,191,z=219,mat=navy)
            put(cube,1572,by,2,273,171,z=229,mat=art)
        for sx in (-1,1):
            for sy in (-1,1):
                put(cube,905*sx,sy*359,712,104,20,z=438,mat=navy)
                put(cube,905*sx,sy*359,676,46,5,z=433,mat=cyan)
                for dx in (-291,291):put(cube,905*sx+dx,sy*359,7,7,275,z=458,mat=steel)
        for sy in (-1,1):
            put(cube,-1572,sy*388,12,753,36,z=127,mat=navy)
            put(cube,-1564,sy*388,4,743,4,z=151,mat=cyan)
        if name!='Billiards':
            for sx in (-1,1):
                for bx in (531,910,1285):
                    put('/Game/Models/Orion/RoomEquipment/SM_OrionTransitBench',sx*bx,-699,84,219,102,-90*side)
        if name=='Crew lounge':
            for sx in (-1,1):
                for bx in (441,715,990,1265):
                    put('Arcade_Machine',sx*bx,708,90,72,186,-90*side)
        if name=='Card casino':
            for sx in (-1,1):
                for bx in (642,991,1330):
                    put('Arcade_Machine',sx*bx,708,90,72,186,-90*side)

        if name=='Billiards':
            for bx in (-1140,-515,515,1140):
                for by in (-370,371):
                    put('Pool_Table',bx,by,255,142,86)
                    put('Pool_Rack',bx-41,by,34,31,4,z=86)
            for sx in (-1,1):
                for by in (-370,371):put('Pool_Cue_Stand',sx*1510,by,36,31,132)
                put('/Game/Models/Orion/RoomEquipment/SM_OrionTransitBench',sx*1490,16,78,180,92,180 if sx<0 else 0)
        elif name=='Card casino':
            for bx in (-1090,-482,482,1090):
                cards(bx,354)
                if abs(bx)>500:cards(bx,-348)
                else:booth(bx,-334)
            put('/Game/ThirdPerson/OrionRecreation/SM_Register',1360,0,202,221,260,90)
            for by,label in zip((-480,-240,0,240,480),('BLACKJACK','VIDEO POKER','BINGO','DICE SLOTS','SLOTS')):
                put('/Game/ThirdPerson/OrionRecreation/SM_ArcadeMachine',-1425,by,110,106,180,180,mat=navy)
                put(cube,-1425,by,112,112,7,mat=steel)
                mat=assets.load_asset('/Game/ThirdPerson/OrionRecreation/M_CV6_'+label.replace(' ',''))
                assert mat
                put('/Engine/BasicShapes/Plane',-1393,by,91,51.1875,.01,z=125,mat=mat)
                items[-1].set_editor_property('transform',u.Transform(location=u.Vector(-1393,side*by,125),
                    rotation=u.Rotator(yaw=-90,roll=90),scale=u.Vector(.91,.511875,1)))
                put(cube,-1419,by,103,115,23,z=180,mat=navy)
                put(cube,-1366,by,3,112,3,z=179,mat=cyan)
                plaque=u.OrionInteriorSign()
                plaque.set_editor_properties(dict(transform=u.Transform(location=origin+u.Vector(-1365,side*by,193)),text=label,size=10))
                newsigns.append(plaque)
            plaque=u.OrionInteriorSign()
            plaque.set_editor_properties(dict(transform=u.Transform(location=origin+u.Vector(-482,side*347,224),rotation=u.Rotator(yaw=-90*side)),text='MWR   /   RING POKER',size=9))
            newsigns.append(plaque)
            put(cube,-482,354,165,10,31,z=208,mat=navy)
            for dx in (-70,70):put(cube,-482+dx,354,3,3,494,z=239,mat=steel)
            counter(0,588,360)
            cabinet(0,738)
        elif name=='Fleet bar':
            for bx in (-915,915):
                for dx in (-202,202):cabinet(bx+dx,739)
                counter(bx,462,804)
                for n in range(-3,4):put('Chair',bx+102*n,351,54,58,114,90*side)
                for dx in (-297,286):booth(bx+dx,-332)
            drinks(-132,723)
        else:
            for bx in (-1220,-648,648,1220):
                booth(bx,410)
                if abs(bx)>800:booth(bx,-336)
                else:put('Foosball',bx,-336,155,105,92)
            drinks(-132,723)
            for s in (-1,1):put('Arcade_Machine',s*1500,0,90,72,186,180 if s>0 else 0)
        verify_seats(items,name)
        p=u.OrionQuartersPlacement()
        p.set_editor_properties(dict(room_class=cls,transform=u.Transform(location=origin),furnishings=items))
        group.append(p)
        counts=collections.Counter(f.get_editor_property('mesh').get_path_name() for f in items)
        report.append(dict(actor=r['code'],label=r['code']+' '+name,origin_cm=[x,18700*side,z],section=obj.get_path_name(),contents=[dict(asset=k,count=v) for k,v in sorted(counts.items())]))
    checked=0
    for p in group:
        parent=p.get_editor_property('transform')
        for f in p.get_editor_property('furnishings'):
            mesh=f.get_editor_property('mesh')
            if mesh.get_name() not in ('SM_Arcade_Machine','SM_Pinball_Machine'):continue
            tr=f.get_editor_property('transform')
            at=parent.transform_location(tr.transform_location(mesh.get_bounds().origin))
            forward=parent.rotation.rotate_vector(tr.rotation.rotate_vector(u.Vector(1,0,0)))
            dx=round((at.x-48000)/3200)*3200+48000-at.x
            dy=18700*side-at.y
            assert forward.x*dx+forward.y*dy>480,(at,forward)
            checked+=1
    assert checked==24,checked
    u.log('RecFacing '+str((deck,side,checked)))
    pending.append((obj,group))
assert len(report)==16
for obj,group in pending:
    obj.set_editor_property('rooms',group)
    assert assets.save_loaded_asset(obj,False)
    u.log('RecSection '+obj.get_path_name())
lights=[l for l in lights if not any((l.get_editor_property('position')-n.get_editor_property('position')).length()<.1 for n in newlights)]
signs=[s for s in signs if not any((s.get_editor_property('transform').translation-n.get_editor_property('transform').translation).length()<.1 for n in newsigns)]
layout.set_editor_property('lights',lights+newlights)
layout.set_editor_property('interior_signs',signs+newsigns)
assert assets.save_loaded_asset(layout,False)
(root/'Saved/RecInventory.json').write_text(json.dumps(report))
u.log('RecComplete '+str(len(report)))
# Finish the standard fit with fitted cinema rooms and the table hold-downs.
import runpy
for script in ('FitOrionCinemas','MountOrionCardTables'):
    runpy.run_path(str(root/'Script'/(script+'.py')))

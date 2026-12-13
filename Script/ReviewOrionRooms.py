"""Non-saving inspection of the core review world, with current runtime furnishings."""
import unreal as u,json,math,traceback
from pathlib import Path
root=Path(u.Paths.project_dir()).resolve()
out=root/'Saved/OrionWalkAfter'
out.mkdir(exist_ok=True)
assert u.get_editor_subsystem(u.LevelEditorSubsystem).load_level('/Game/ThirdPerson/Maps/OrionCentralCoreReview')
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
layout=assets.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
data=json.loads((root/'ArtSource/Assets/Orion/Wayfinding/DeckPlans/OrionDeckPackPlacement.json').read_text())
floors={'12':-654.1747139,'13':-2034.1747139,'14':-5500.}
sections=[]
for ref in layout.get_editor_property("interior_sections"):
    cell=ref.get_editor_property("cell")
    suffix="_".join(("N" if n<0 else "P")+str(abs(n)) for n in (cell.x,cell.y,cell.z))
    obj=assets.load_asset("/Game/Models/Orion/LaunchBay/InteriorSections/DA_OrionRooms_"+suffix)
    assert isinstance(obj,u.OrionRoomSection),ref
    sections.append((obj,"rooms",list(obj.get_editor_property("rooms"))))
sections.append((layout,"officer_quarters",list(layout.get_editor_property("officer_quarters"))))
world=u.get_editor_subsystem(u.UnrealEditorSubsystem).get_editor_world()
actors=u.get_editor_subsystem(u.EditorActorSubsystem)
V=u.Vector
placements={tuple(round(v) for v in (t.x,t.y,t.z)):p for _,_,group in sections for p in group for t in [p.get_editor_property('transform').translation]}
applied=0
seen=set()
for a in actors.get_all_level_actors():
 if isinstance(a,u.OrionOfficerQuarters):
  v=a.get_actor_location()
  p=placements.get((round(v.x),round(v.y),round(v.z)))
  if p and (v.z<0 or 'MessSection' in p.get_editor_property('room_class').get_name()):
   if not p.get_editor_property('furnishings'):
    seen.add((round(v.x),round(v.y),round(v.z)))
    continue
   a.set_editor_property('furnishings',p.get_editor_property('furnishings'))
   a.rebuild_furnishings()
   seen.add((round(v.x),round(v.y),round(v.z)))
   applied+=1
for key,p in placements.items():
 if key in seen or not any(abs(key[2]-z)<2 for z in (-234,-654,-2034,-5500)):continue
 t=p.get_editor_property('transform')
 u.log('ReviewMissing '+str(key))
 a=actors.spawn_actor_from_class(p.get_editor_property('room_class'),t.translation,t.rotation.rotator(),transient=True)
 a.set_editor_property('furnishings',p.get_editor_property('furnishings'))
 a.rebuild_furnishings()
u.log('ReviewApplied '+str(applied))
# Mirror the corrected port cube instances in this temporary editor world.
for actor in actors.get_all_level_actors():
 for comp in actor.get_components_by_class(u.StaticMeshComponent):
  if not comp.static_mesh or comp.static_mesh.get_path_name()!='/Engine/BasicShapes/Cube.Cube':continue
  inst=isinstance(comp,u.InstancedStaticMeshComponent)
  for j in range(comp.get_instance_count() if inst else 1):
   tr=comp.get_instance_transform(j,True) if inst else comp.get_world_transform()
   v=tr.translation
   if 55000<=v.x<=66300 and -13400<=v.y<=-11800 and -2040<v.z<-1680 and tr.scale3d.y<0:
    tr.scale3d=V(tr.scale3d.x,-tr.scale3d.y,tr.scale3d.z)
    if inst:comp.update_instance_transform(j,tr,True,True,True)
    else:comp.set_world_scale3d(tr.scale3d)

def spawn(cls,pos):return actors.spawn_actor_from_class(cls,pos,u.Rotator(),transient=True)
stage=V(0,0,5000)
cam=spawn(u.SceneCapture2D,stage).get_component_by_class(u.SceneCaptureComponent2D)
rt=u.RenderingLibrary.create_render_target2d(world,640,360,u.TextureRenderTargetFormat.RTF_RGBA8)
cam.set_editor_property('always_persist_rendering_state',True)
pp=cam.get_editor_property('post_process_settings')
pp.set_editor_properties(dict(override_auto_exposure_min_brightness=True,override_auto_exposure_max_brightness=True,auto_exposure_min_brightness=-3.5,auto_exposure_max_brightness=-3.5,override_motion_blur_amount=True,motion_blur_amount=0))
cam.set_editor_property('post_process_settings',pp)
cam.set_editor_properties(dict(capture_every_frame=False,capture_on_movement=False,texture_target=rt,capture_source=u.SceneCaptureSource.SCS_FINAL_COLOR_LDR))
# Preview the normal shift with the actual baked local fixtures, without a camera light.
for actor in actors.get_all_level_actors():
 if isinstance(actor,u.PointLight):actor.get_component_by_class(u.PointLightComponent).set_visibility(False)
fixtures=[]
for f in layout.get_editor_property('lights'):
 v=f.get_editor_property('position')
 if not f.get_editor_property('alert_light'):
  fixtures.append((v,f.get_editor_property('intensity'),f.get_editor_property('radius')))
pool=[]
def illuminate(pos):
 used=0
 for v,lumens,radius in fixtures:
  if abs(v.z-pos.z)>radius or (v-pos).length()>radius+1400:continue
  if used>=len(pool):
   actor=spawn(u.PointLight,stage)
   c=actor.get_component_by_class(u.PointLightComponent)
   c.set_mobility(u.ComponentMobility.MOVABLE)
   c.set_editor_property('intensity_units',u.LightUnits.LUMENS)
   c.set_editor_property('specular_scale',.35)
   c.set_cast_shadows(False)
   pool.append((actor,c))
  actor,c=pool[used]
  actor.set_actor_location(v,False,True)
  c.set_attenuation_radius(radius)
  c.set_intensity(lumens)
  c.set_visibility(True)
  used+=1
 for _,c in pool[used:]:c.set_visibility(False)
D=json.loads((root/'ArtSource/Assets/Orion/Wayfinding/DeckPlans/OrionRoomIndex.json').read_text(encoding='utf8'))['decks']
shots=[]
def walk(deck,code,x,y,z,dx,dy,dist):
 start=V(x*100,y*100,z)
 axis=V(dx,dy,0)
 def hit(a,b):
  h=u.SystemLibrary.capsule_trace_single(world,a,b,34.,84.,u.TraceTypeQuery.TRACE_TYPE_QUERY1,False,[],u.DrawDebugTrace.NONE,True)
  if not h:return ''
  try:actor=h.to_tuple()[9]
  except Exception:return 'hit'
  return actor.get_actor_label() if hasattr(actor,'get_actor_label') else str(actor)
 for k,s in enumerate([105,dist*.52,dist]):
  pos=start+axis*s
  ground=hit(pos+V(0,0,106),pos-V(0,0,12))
  stop=hit(pos+V(0,0,95),pos+V(0,0,95)+axis*45)
  shots.append([deck,code,k,pos.x,pos.y,z,math.degrees(math.atan2(dy,dx))+(-24,29,-12)[k],ground,stop])
for i in range(9,15):
 d=D[str(i)]
 for r in d['rooms']:
  if i<11 and r['name'] not in ('Officers mess','Crew mess'):continue
  if r.get('shared_entry'):continue
  x,y=r['door']
  if i==11 and r['source']=='OrionD11ApprovedRooms' and 'F00' not in r['code']:
   a,b,c,e=r['bounds']
   dx,dy=(1 if (a+c)*.5>x else -1),0
  else:dx,dy=0,r['side']
  walk(i,r['code'],x,y,d['floor_z_cm'],dx,dy,450)
  if r.get('galley'):
   gx,gy=r['door']
   if i==11:
    gx=(r['bounds'][0]+r['bounds'][2])/2
    gy=8.3*r['side']
   else:gy=(4 if i==9 else 3.5)*r['side']
   for k,ang in enumerate([90,0,180]):
    shots.append([i,r['code']+' Galley',k,gx*100,gy*100+r['side']*(790 if i==11 else 876),d['floor_z_cm'],ang+(180 if r['side']<0 else 0),'',''])
 if i<11:continue
 for a in d['named_areas']:
  x,y=a['center_xy_m']
  walk(i,a['name'],x-8,y,d['floor_z_cm'],1,0,1600)
 for j,route in enumerate(data.get(str(i),{}).get('routes',[])):
  xs,ys=zip(*route['outline'])
  walk(i,'Passage '+str(j+1),min(xs)+1,sum((min(ys),max(ys)))/2,d['floor_z_cm'],1,0,(max(xs)-min(xs)-2)*100)
if globals().get('DINING',False):
 out=root/'Saved/OrionDiningLit'
 out.mkdir(exist_ok=True)
 shots=[s for s in shots if s[0]==13 and ('D13-P-' in s[1] or 'Passage' in s[1])]
 routes=[]
 for r in D['11']['rooms']:
  if not r['name'].endswith(' Squadron Bar'):continue
  side=r['side']
  for k in range(8):shots.append([11,r['code'],k,(r['bounds'][0]+r['bounds'][2])*50+side*231,side*1500,D['11']['floor_z_cm'],-90*side,1,''])
 for item in layout.get_editor_property('decals'):
  mat=item.get_editor_property('material')
  if not mat or '/Orion/Squadrons/' not in mat.get_path_name():continue
  tr=item.get_editor_property('transform')
  decal=actors.spawn_actor_from_class(u.DecalActor,tr.translation,tr.rotation.rotator(),transient=True).get_component_by_class(u.DecalComponent)
  decal.set_editor_property('decal_size',item.get_editor_property('size'))
  decal.set_decal_material(mat)
 for sign in layout.get_editor_property('interior_signs'):
  text=str(sign.get_editor_property('text'))
  if not any(label in text for label in ('MESS   /','SERVING LINE','TRAY RETURN','WASH HANDS','GALLEY\nCREW')):continue
  t=sign.get_editor_property('transform')
  actor=actors.spawn_actor_from_class(u.TextRenderActor,t.translation,t.rotation.rotator(),transient=True)
  renderer=actor.get_component_by_class(u.TextRenderComponent)
  renderer.set_text(text)
  renderer.set_world_size(sign.get_editor_property('size'))
  renderer.set_horizontal_alignment(u.HorizTextAligment.EHTA_CENTER)
  renderer.set_vertical_alignment(u.VerticalTextAligment.EVRTA_TEXT_CENTER)
  renderer.set_text_render_color(u.Color(144,221,255,255))
 for i in (9,10,11):
  d=D[str(i)]
  for r in d['rooms']:
   if not r.get('galley'):continue
   small=i==11
   cx=(r['bounds'][0]+r['bounds'][2])*50
   side=r['side']
   cy=side*{9:400,10:350,11:830}[i]
   staff={9:815,10:1065,11:361}[i]
   y={9:615,10:603,11:414}[i]
   galley={9:842,10:795,11:706}[i]
   entry=(r['door'][0]*100-cx)*side
   sign=1 if entry>0 else -1
   keys=([(sign*365,420,180 if sign>0 else 0,-10),(sign*178,415,245 if sign>0 else -64,-19),
          (0,417,270,-14),(0,418,380,-10),(0,420,450,-7),(0,420,386,-6)]
        if small else [(0,-12,90,-9),(0,130,143,-15),(0,269,179,-18),(0,287,91,-11),
                       (0,298,9,-17),(0,490,61,-8),(0,y,90,-7),(0,y,15,-8)])
   keys.extend([(staff*.54,y,14,-8),(staff,y,61,-6),(staff,galley,146,-14),
                (staff*.6,galley,174,-13),(70,galley,140,-28),(-122,galley,116,-28),
                (-122,galley,220,-10),(-122,galley,281,-12)])
   if not small:
    keys[2:3]=[(0,269,190,4),(0,289,241,-7)]
    aisle=707 if i==9 else 862
    keys[5:]=[(0,298,9,-9),(aisle,299,0,0),(aisle,299,-76,-3),(aisle,299,0,5),
              (aisle,299,82,-6),(aisle,y,156,-4),(0,y,90,-7),(0,y,15,-8)]+keys[9:]
   else:
    keys[2:3]=[(0,417,270,4),(0,417,270,-14)]
   steps=14 if r['code'] in ('D09-S-10','D11-F08-S-24','D10-F03-P-05') else 1
   if globals().get('CHECK',False):
    if steps==1:continue
    steps=1
   begin=len(shots)
   for a,b in zip(keys,keys[1:]):
    distance=math.hypot(a[0]-b[0],a[1]-b[1])
    frames=max(steps,round(distance/15),round(abs((b[2]-a[2]+180)%360-180)/5)) if steps>1 else 1
    for frame in range(frames):
     t=frame/frames
     blend=t*t*(3-2*t)
     x=a[0]+t*(b[0]-a[0])
     yy=a[1]+t*(b[1]-a[1])
     yaw=a[2]+blend*((b[2]-a[2]+180)%360-180)
     pitch=a[3]+blend*(b[3]-a[3])
     shots.append([i,r['code'],frame,cx+side*x,cy+side*yy,d['floor_z_cm'],yaw+(180 if side<0 else 0),pitch,''])
   routes.append((r['code'],begin,len(shots),steps))
 (out/'routes.json').write_text(json.dumps(routes))
elif globals().get('FOCUSED',False):
 out=root/'Saved/OrionWalkFinal'
 out.mkdir(exist_ok=True)
 shots=[s for s in shots if s[0]==13 or 'F08' in s[1] or 'D09-P-09' in s[1] or 'D10-F03-P-05' in s[1]]
(out/'shots.json').write_text(json.dumps(shots))
u.log('ReviewShots '+str(len(shots)))
n=-35
def finish():
 u.unregister_slate_post_tick_callback(cb);u.EditorPythonScripting.set_keep_python_script_alive(False)
def tick(dt):
 global n
 try:
  if n>=len(shots):finish();return
  if n>=0:
   i,code,k,x,y,z,yaw,*_=shots[n]
   pos=V(x,y,z+161)
   illuminate(pos)
   cam.set_world_location_and_rotation(pos,u.Rotator(pitch=shots[n][7] if isinstance(shots[n][7],(int,float)) else -9,yaw=yaw),False,True)
   cam.set_editor_property('camera_cut_this_frame',True)
   cam.capture_scene()
   u.RenderingLibrary.export_render_target(world,rt,str(out),'F%04d.png'%n)
   file=out/('F%04d.png'%n)
   with file.open('r+b') as stream:
    data=stream.read()
    stream.truncate(data.index(b'IEND\xaeB\x60\x82')+8)
   if n%30==0:u.log('ReviewStep '+str(n))
  n+=1
 except Exception:
  u.log_error(traceback.format_exc());finish()
cb=u.register_slate_post_tick_callback(tick)
u.EditorPythonScripting.set_keep_python_script_alive(True)

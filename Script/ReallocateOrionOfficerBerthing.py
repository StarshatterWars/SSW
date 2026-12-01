"""Give the ops mezzanine and Deck 10 officer berths and move their enlisted racks below."""
import runpy
from pathlib import Path

wing = runpy.run_path(str(Path(__file__).with_name('ExpandOrionOfficerBerthing.py')))
globals().update({name: wing[name] for name in (
    'unreal','levels','actors','assets','panel','lamp','sign','matte','slate',
    'parts','place_bedroom','FLOORS')})
folder = 'Orion officer allocation'
for helper in (panel, lamp, sign):
    helper.__globals__['folder'] = folder

scene = actors.get_all_level_actors()
mezz = []
deck_ten = []
crew_props = []
z = FLOORS[0][1]
lower = FLOORS[2][1]
for actor in scene:
    label = actor.get_actor_label()
    p = actor.get_actor_location()
    if label.startswith('Ready room review / CREW SERVICES sign'):
        mezz.append(p)
        actor.get_component_by_class(unreal.TextRenderComponent).set_text('M-04  OFFICER CABIN')
    elif label.startswith(('Ready room review / Enlisted ', 'Ready room review / Communal ',
                           'Ready room review / communal head ', 'Ready room review / communal toilet ',
                           'Ready room review / communal shower ')):
        crew_props.append(actor)
    elif label.startswith('CREW QUARTERS 10-') and isinstance(actor,unreal.TextRenderActor):
        deck_ten.append(p)
        actor.get_component_by_class(unreal.TextRenderComponent).set_text(
            label.replace('CREW QUARTERS','OFFICER QUARTERS'))
    elif (str(actor.get_folder_path()) == 'Orion accommodations'
          and label in ('Two-person bunk','Berth locker')):
        center, _ = actor.get_actor_bounds(False)
        if center.y > 2800 and z*100 < center.z < (z+2)*100:
            crew_props.append(actor)

assert len(mezz)==1 and len(deck_ten)==3, (mezz,deck_ten)
racks = [a for a in crew_props if 'rack' in a.get_actor_label() or 'bunk' in a.get_actor_label()]
lockers = [a for a in crew_props if 'locker' in a.get_actor_label().lower()]
assert len(racks)==16 and len(lockers)==14, (len(racks),len(lockers))
for actor in scene:
    if actor.get_actor_label().startswith('Crew mess annex end wall'):
        p = actor.get_actor_location()
        if abs(p.x-56009)<4 and p.y>1900 and abs(p.z-(lower+1.8)*100)<4:
            assert actors.destroy_actor(actor)

# Connect the new enlisted berthing to the Deck 12 crew mess, clear of the medbay.
panel('Enlisted annex deck',526,560,27,41,lower-.24,lower,slate)
panel('Enlisted annex ceiling',526,560,27,41,lower+3.6,lower+3.8,slate)
for y in (27,41):
    panel('Enlisted annex side bulkhead',526,560,y-.09,y+.09,lower,lower+3.6)
panel('Enlisted annex aft bulkhead',526,526.18,27,41,lower,lower+3.6)
for a,b in ((19,29.5),(33,41)):
    panel('Crew mess entry return',560,560.18,a,b,lower,lower+3.6)
panel('Enlisted annex passage header',560,560.18,29.5,33,lower+2.45,lower+3.6)
sign('DECK 12 / ENLISTED BERTHING',560.23,31.25,lower+2.6,0)
for x in (529,537,545,553,558):
    lamp(x,33,lower+3.3,680,860)
for fixtures, y_rows in ((racks,(35,38.5)), (lockers,(28,40.2))):
    for index,actor in enumerate(fixtures):
        origin = actor.get_actor_location()
        x = 529 + (index%8)*3.8
        y = y_rows[index//8]
        center,extent = actor.get_actor_bounds(False)
        actor.set_actor_location(origin+unreal.Vector(x*100-center.x,y*100-center.y,
                                lower*100-center.z+extent.z),False,False)
        actor.set_folder_path(unreal.Name(folder+'/Deck 12 enlisted annex'))
for actor in crew_props:
    if actor not in racks and actor not in lockers:
        assert actors.destroy_actor(actor)
# The Deck 12 crew head remains shared. Fit private heads from the bedroom template.
for index,p in enumerate(sorted(deck_ten,key=lambda point:point.y),1):
    place_bedroom(f'Deck 10 / Starboard cabin {index}',parts,
                  unreal.Vector(62230,p.y-200,z*100),folder=folder)
p = mezz[0]
assert p.y>0 and abs(p.x-64750)<100,p
place_bedroom('Ops mezzanine / Cabin M-04',parts,
              unreal.Vector(p.x-163.5,365,p.z-317),folder=folder)
for actor in scene:
    if isinstance(actor,unreal.TextRenderActor) and actor.get_actor_label().startswith('Ready room review / crew locator'):
        component = actor.get_component_by_class(unreal.TextRenderComponent)
        old = str(component.get_editor_property('text'))
        if 'PILOT BERTHS' in old:
            component.set_text(old.replace('CREW SERVICES','OFFICER CABIN M-04'))
assert levels.save_current_level()
unreal.log('ORION_OFFICER_ALLOCATION_SAVED cabins=87 relocated_racks=16')

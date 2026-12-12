"""Orion fighter-transfer blockout in carrier-local meters."""
from math import atan, degrees, hypot

LOWER = -55.0
CROSSING = -30.7
RECOVERY = -20.341747139
RECOVERY_LOWER = -43.0
LAUNCH_LANES = (-63.66682357, -31.83341179, 31.83341179, 63.66682357)
RECOVERY_LANES = (-259.374, 259.374)
FIGHTER = (118.5 * 24 / 95.88, 96.45 * 24 / 95.88)
PLATFORM = (40., 34.)


def layout(shared_lifts=False):
    pieces, lights = [], []

    def box(name, x0, x1, y0, y1, z0, z1, kind='wall'):
        assert x0 < x1 and y0 < y1 and z0 < z1, name
        pieces.append(dict(name=name, center=((x0+x1)/2, (y0+y1)/2, (z0+z1)/2),
                           size=(x1-x0, y1-y0, z1-z0), rotation=(0., 0.), kind=kind))

    def slab(name,x0,x1,y0,y1,z,kind='deck'):
        box(name,x0,x1,y0,y1,z-.36,z,kind)

    def ramp(name,x0,x1,y0,y1,z0,z1,axis):
        width, depth = x1-x0, y1-y0
        run = width if axis == 'x' else depth
        angle = degrees(atan((z1-z0)/run))
        pieces.append(dict(name=name, center=((x0+x1)/2, (y0+y1)/2, (z0+z1)/2-.18),
                           size=(hypot(run,z1-z0) if axis == 'x' else width,
                                 hypot(run,z1-z0) if axis == 'y' else depth,.36),
                           rotation=(angle if axis=='x' else 0., angle if axis=='y' else 0.), kind='deck'))

    def mirrored(side,low,high):
        return sorted((side*low,side*high))

    assert min(PLATFORM[i]-FIGHTER[i] for i in range(2))>8
    assert hypot(*FIGHTER)+8<48
    slab('Transverse junction deck',-427,-379,-134,134,CROSSING)
    box('Transverse junction roof',-427,-379,-134,134,3.3,3.8)
    # The Deck 11 personnel passage crosses this wall above fighter traffic.
    deck11 = -2.341747139
    box('Transverse junction far wall below Deck 11',-427.4,-427,-134,134,CROSSING-.18,deck11)
    box('Transverse junction far wall port return',-427.4,-427,-134,-3,deck11,3.55)
    box('Transverse junction far wall starboard return',-427.4,-427,3,134,deck11,3.55)
    box('Transverse junction far wall header',-427.4,-427,-3,3,deck11+3.5,3.55)
    for a,b in ((-134.,-34.),(34.,134.)):
        box('Transverse wall beside main route',-379,-378.6,a,b,CROSSING-.18,3.55)
    ramp('Lower deck approach ramp',-379,-127,-34,34,CROSSING,LOWER,'x')
    for side in (-1,1):
        y0,y1=mirrored(side,34.,34.4)
        # A clear rectangular envelope above the entire sloping deck.
        box('Approach sidewall',-379,-127,y0,y1,LOWER-.25,3.55)
    box('Approach roof',-379,-127,-34.4,34.4,3.3,3.8)
    slab('Main fighter transport deck',-127,675,-34,34,LOWER)
    if shared_lifts:
        box('Main fighter transport ceiling aft of wells',-127,625.4,-34.4,34.4,-21,-20.5)
        box('Main fighter transport ceiling between wells',625.4,675,-17.75011768,17.75011768,-21,-20.5)
    else:
        box('Main fighter transport ceiling',-127,675,-34.4,34.4,-21.,-20.5)

    for side,side_name,lane in zip((-1,1),('Port','Starboard'), RECOVERY_LANES):
        recovery_half_width = 30. if shared_lifts else 17.
        y0,y1=mirrored(side,134.,abs(lane)-recovery_half_width)
        ramp(side_name+' recovery branch ramp',-427,-379,y0,y1,
             CROSSING if side>0 else RECOVERY_LOWER, RECOVERY_LOWER if side>0 else CROSSING,'y')
        wall_y0,wall_y1=mirrored(side,134.,abs(lane)-max(25.4,recovery_half_width))
        for x0,x1 in ((-427.4,-427.),(-379.,-378.6)):
            box(side_name+' branch sidewall',x0,x1,wall_y0,wall_y1,RECOVERY_LOWER-.25,3.55)
        a,b=mirrored(side,134.,223.)
        box(side_name+' branch overhead',-427.4,-378.6,a,b,3.3,3.8)
        a,b=mirrored(side,223.,abs(lane)-recovery_half_width)
        box(side_name+' recovery lift approach soffit',-427.4,-378.6,a,b,-21.05,-20.74)
        if shared_lifts:
            slab(side_name+' recovery lift lower landing',-431,-341,lane-30,lane+30,RECOVERY_LOWER-1.4)
        else:
            slab(side_name+' recovery lift lower landing',-427,-379,lane-17,lane+17,RECOVERY_LOWER-.91)

        if shared_lifts:
            # A separate review blockout. Preserve the current approach datum.
            chamber_x = (-436., -335.)
            well_x = (-431., -341.)
            well_y = (lane-30., lane+30.)
            chamber_y = (lane-34., lane+34.)
            slab(side_name+' recovery room approach sill',-438.5,-436.,lane-24,lane+24,RECOVERY-.008)
            for x0,x1,y0,y1 in (
                (chamber_x[0],well_x[0],*chamber_y), (well_x[1],chamber_x[1],*chamber_y),
                (*well_x,chamber_y[0],well_y[0]), (*well_x,well_y[1],chamber_y[1]),
            ):
                slab(side_name+' expanded recovery deck ring',x0,x1,y0,y1,RECOVERY)
            box(side_name+' expanded recovery platform',*well_x,*well_y,RECOVERY-1.4,RECOVERY,'lift')
            for lo,hi in ((chamber_y[0]-.4,chamber_y[0]), (chamber_y[1],chamber_y[1]+.4)):
                box(side_name+' expanded recovery sidewall',*chamber_x,lo,hi,RECOVERY-.15,RECOVERY+20.)
            box(side_name+' expanded recovery end wall',chamber_x[1],chamber_x[1]+.4,*chamber_y,RECOVERY-.15,RECOVERY+20.)
            box(side_name+' expanded recovery roof',*chamber_x,*chamber_y,RECOVERY+20.,RECOVERY+20.5)
        else:
            slit0,slit1=lane-17,lane+17
            slab(side_name+' recovery room approach sill',-438.5,-435.99,lane-24,lane+24,RECOVERY-.008)
            for x0,x1,y0,y1 in ((-436,-423.,lane-25,lane+25),(-383.,-375.,lane-25,lane+25),
                                 (-423.,-383.,lane-25,slit0),(-423.,-383.,slit1,lane+25)):
                slab(side_name+' recovery room deck ring',x0,x1,y0,y1,RECOVERY)
            box(side_name+' recovery room roof',-436,-375,lane-25,lane+25,RECOVERY+25,RECOVERY+25.5)
            for a,b in ((lane-25.4,lane-25),(lane+25,lane+25.4)):
                box(side_name+' recovery room wall',-436,-375,a,b,RECOVERY-.15,RECOVERY+25.1)
            box(side_name+' recovery room end wall',-375.4,-375,lane-25.4,lane+25.4,RECOVERY-.15,RECOVERY+25.1)
            box(side_name+' recovery elevator',-422.90,-383.10,slit0+.10,slit1-.10,RECOVERY-.91,RECOVERY,'lift')
        lights.extend(((side_name+' recovery room lighting',(-402,lane,RECOVERY+21)),
                       (side_name+' branch lighting',(-403,side*175,-8))))

        outboard = ((-110.,130.,'Fighter parking'),(130.,345.,'Fighter workshops'),(345.,563.,'Machine shops'))
        for x0,x1,name in outboard:
            y0,y1=mirrored(side,34.,84.)
            slab(side_name+' '+name+' deck',x0,x1,y0,y1,LOWER-.008)
            height=40 if name=='Fighter workshops' else 34
            box(side_name+' '+name+' roof',x0,x1,y0,y1,LOWER+height,LOWER+height+.40)
            outer0,outer1=mirrored(side,83.6,84.)
            box(side_name+' '+name+' back wall',x0,x1,outer0,outer1,LOWER-.20,LOWER+height+.1)
            room_x=(x0+x1)/2
            wall0,wall1=mirrored(side,34.,34.4)
            for a,b in ((x0,room_x-22),(room_x+22,x1)):
                box(side_name+' '+name+' frontage',a,b,wall0,wall1,LOWER-.2,LOWER+34.1)
            box(side_name+' '+name+' door header',room_x-22,room_x+22,wall0,wall1,LOWER+19,LOWER+34.1)
            box(side_name+' '+name+' dividing wall',x0,x0+.35,y0,y1,LOWER-.2,LOWER+height)
            lights.append((side_name+' '+name+' light',(room_x,side*59,LOWER+height-4)))
            if name=='Fighter parking':
                for spot in range(4):
                    center=x0+30+spot*56
                    a,b=mirrored(side,42.,80.)
                    box(f'{side_name} parking outline {spot+1}',center-20,center+20,a,b,LOWER-.006,LOWER+.015,'mark')
            else:
                for delta in (-50.,50.):
                    a,b=mirrored(side,73.,81.)
                    box(side_name+' '+name+' equipment plinth',room_x+delta-6,room_x+delta+6,a,b,LOWER,LOWER+1,'equipment')
        y0,y1=mirrored(side,34.,34.4)
        for a,b in ((-127.,-110.),(563.,622.)):
            box(side_name+' main transport sidewall',a,b,y0,y1,LOWER-.20,-20.8)
        y0,y1=mirrored(side,34.,82.)
        slab(side_name+' launch lift staging deck',622.,675.,y0,y1,LOWER-.008)
        if shared_lifts:
            box(side_name+' launch staging roof aft of well',622.,625.4,y0,y1,-21,-20.5)
            edge0,edge1=mirrored(side,77.75011768,82.)
            box(side_name+' launch staging roof beside well',625.4,675.,edge0,edge1,-21,-20.5)
        else:
            box(side_name+' launch staging roof',622.,675.,y0,y1,-21,-20.5)

    if shared_lifts:
        for side, name in ((-1,'Port'), (1,'Starboard')):
            well_y = mirrored(side,17.75011768,77.75011768)
            chamber_y = mirrored(side,13.75,81.75)
            for x0,x1,y0,y1 in (
                (621.4,625.4,*chamber_y), (715.4,715.5,*chamber_y),
                (625.4,715.4,chamber_y[0],well_y[0]), (625.4,715.4,well_y[1],chamber_y[1]),
            ):
                slab(name+' extended ready-room deck ring',x0,x1,y0,y1,RECOVERY)
            box(name+' shared launch platform',625.4,715.4,*well_y,RECOVERY-1.4,RECOVERY,'lift')
            for lo,hi in ((chamber_y[0]-.4,chamber_y[0]), (chamber_y[1],chamber_y[1]+.4)):
                box(name+' extended ready-room sidewall',621.4,715.5,lo,hi,RECOVERY-.15,RECOVERY+20.)
            box(name+' extended ready-room roof',621.4,715.5,*chamber_y,RECOVERY+20.,RECOVERY+20.5)
            lights.append((name+' extended ready-room lighting',(670.4, side*47.75,RECOVERY+18.)))
    else:
        for number,lane in enumerate(LAUNCH_LANES,1):
            # These thresholds meet the existing launch lift shafts at their inboard edges.
            slab(f'Existing launch lift {number} lower threshold',674.98,675.52,lane-13.8,lane+13.8,LOWER)
    for x in range(-330,666,85):
        lights.append(('Main transfer lighting',(x,0.,-25.)))
    return pieces,lights

"""Lay out the next Orion deck interiors against the surveyed welded slabs."""
import json
from pathlib import Path

from shapely.geometry import LineString, Point, Polygon, box
from shapely.ops import unary_union

from RenderOrionDeckPacks import FRAMES, REROUTES, CONTOURS, CORRIDORS

ROOT = Path(__file__).resolve().parents[1]
DATA=ROOT/'ArtSource/Assets/Orion/Wayfinding/DeckPlans'
HEIGHTS = {5:7200,6:5100,7:3800,8:2825,9:1830,12:-654.1747139,13:-2034.1747139,14:-5500}
LOWER = json.loads((ROOT/'Saved/Automation/OrionDeck121314SlabTopology.json').read_text())

TEMPLATES={
    5: ('Briefing','Training','Planning','Crew services','Duty offices','Crew berths','Communal heads'),
    6: ('Medical triage','Service stores','Research lab','Crew services','Medbay','Crew berths','Communal heads'),
    7: ('Training','Duty offices','Supply stores','Crew services','Maintenance','Crew berths','Communal heads'),
    8: ('Crew lounge','Quiet rooms','Recreation lockers','Crew services','Medbay','Crew berths','Communal heads'),
    9: ('Crew lounge','Quiet rooms','Recreation lockers','Crew services','Crew mess','Crew berths','Communal heads'),
}
LOWER_ROOMS={
    12: [
        (348,-1,65,'Power distribution'),(390,-1,65,'Maintenance'),(440,-1,65,'Environmental plant'),
        (348,1,65,'Uniform issue'),(390,1,65,'Laundry'),(440,1,65,'Service stores'),
        (415,-1,65,'Aviation equipment store'),(415,1,65,'Aircrew equipment workshop'),
        (466,-1,65,'Environmental service stores'),(466,1,65,'Deck crew support'),
    ],
    13: [(x,side,122,name) for side in (1,-1) for x,name in
         [(575,'Launch support shop'),(607,'Equipment store'),(640,'Maintenance')]],
    14: [(x,side,49,name) for side in (-1,1) for x,name in [
        (-813,'Engineering crew services'),(-773,'Engineering workshop'),(-733,'Damage control stores'),
        (738,'Cargo receiving'),(779,'Freight office'),(820,'Refrigerated stores')]] +
        [(x,side,49,name) for side in (-1,1) for x,name in
         [(-793,'Engineering spares'),(759,'Cargo inspection')]],
}
ROOM_CENTERS=(-727,-691,-614,-577,-521,-459,-399,-367,-307,-273,-235,-201,-141,-105,-73,-31,
              65,92,154,182,202,245,276,307,355,385,415,476,504,527,573)
def polys(g):
    if g.geom_type=='Polygon':
        yield g
    elif hasattr(g,'geoms'):
        for p in g.geoms:
            yield from polys(p)

def edges(g):
    if g.geom_type=='LineString' and g.length>.035:
        pts=list(g.coords)
        yield from ((a,b) for a,b in zip(pts,pts[1:]) if Point(a).distance(Point(b))>.035)
    elif hasattr(g,'geoms'):
        for segment in g.geoms:
            yield from edges(segment)

def area(pieces):
    return unary_union([Polygon(r['outline'],r['holes']).buffer(0) for r in pieces])

def signed(x0,x1,y0,y1,side):
    return box(x0,min(y0*side,y1*side),x1,max(y0*side,y1*side))

def layout(deck):
    upper=deck<=9
    if upper:
        slab=area(CONTOURS[str(deck)])
        frames=[REROUTES.get(deck,{}).get(i,x) for i,x in enumerate(FRAMES,1)]
        existing=area(CORRIDORS[str(deck)])
        connector=620 if deck<=7 else 617
        preserve=[box(110,-39,129.15,39),box(connector-1,-179,661,179)]
        if deck<=7:
            preserve += [signed(305,331,25,53,side) for side in (-1,1)]
        protected=unary_union(preserve)
        routes=[box(-802,-3,-8 if deck==5 else 37,3),box(52,-3,connector+1,3),existing]
        for side in (-1,1):
            routes += [signed(-650,-480,23.5,29.5,side),
                       signed(52,connector+1,24,30,side)]
        routes += [box(x-3,-29.5,x+3,29.5) for x in (*frames,609)]
        specs=[(x,s,3,TEMPLATES[deck][i%len(TEMPLATES[deck])]) for i,x in enumerate(ROOM_CENTERS)
               for s in (-1,1)]
    else:
        slab=unary_union([Polygon([(x/100,y/100) for x,y in t])
                         for p in LOWER[str(deck)]['pieces'] for t in p['triangles']])
        frames=[]
        protected=Polygon()
        specs=LOWER_ROOMS[deck]
        if deck==12:
            routes=[signed(322,479,62,65,side) for side in (-1,1)]
        elif deck==13:
            port_support=box(547,-145,665,-107)
            hull_data=json.loads((ROOT/'Saved/Automation/OrionDeckHullSpanReviewTopology.json').read_text())['13']
            hull_floor=unary_union([Polygon([(x/100,y/100) for x,y in t])
                                    for piece in hull_data['pieces'] for t in piece['triangles']])
            assert hull_floor.covers(port_support) and not slab.intersects(port_support)
            slab=slab.union(port_support)
            routes=[signed(552,660,119,122,side) for side in (-1,1)]
        else:
            routes=[signed(a,b,45,49,side) for side in (-1,1) for a,b in [(-840,-704),(715,838)]]

    hall=unary_union(routes).intersection(slab).difference(protected)
    # Exclude slivers at clip edges. Walkable openings are drawn to the
    # measured shaft and stair enclosures, which retain their existing walls.
    hall=unary_union([p for p in polys(hall) if p.area>5 and p.buffer(-1.05).area>1])
    room_data=[]
    room_shapes=[]
    doors=[]
    for x,side,edge,name in specs:
        half=9 if upper else (8 if name in ('Engineering spares','Cargo inspection') else 11)
        depth=12 if upper else 10
        shape=signed(x-half,x+half,edge,edge+depth,side)
        door=LineString([(x-.87,side*edge),(x+.87,side*edge)])
        if not slab.buffer(.015).covers(shape) or protected.intersection(shape).area>.01:
            continue
        if hall.intersection(shape).area>.01 or door.difference(hall.boundary.buffer(.002)).length>.01:
            continue
        if upper:
            reflected=signed(x-half,x+half,edge,edge+depth,-side)
            reflected_door=LineString([(x-.87,-side*edge),(x+.87,-side*edge)])
            if (not slab.buffer(.015).covers(reflected) or hall.intersection(reflected).area>.01
                or protected.intersection(reflected).area>.01
                or reflected_door.difference(hall.boundary.buffer(.002)).length>.01):
                continue
        assert all(shape.intersection(old).area<.01 for old in room_shapes), (deck,x,name)
        code=f'D{deck:02d}-{"P" if side<0 else "S"}-{len(room_data)+1:02d}'
        room_data.append(dict(code=code,name=name,side=side,bounds=shape.bounds,door=[x,side*edge]))
        room_shapes.append(shape)
        doors.append(door)

    wall_runs=[]
    ceilings=[p.bounds for p in room_shapes]
    for room, shape in zip(room_data, room_shapes):
        if room["code"] in {"D07-P-01", "D07-S-02"}:
            continue
        wall_runs.extend(dict(segment=seg,band=False,lintel=False)
                         for seg in edges(shape.boundary.difference(hall.boundary.buffer(.002))))
    hall_boundary=hall.boundary.difference(protected.buffer(.003))
    if deck in (8, 9):
        # The recreation stair enclosure owns these openings. Deck 9
        # enters straight on; Deck 8 turns through the inboard wall.
        stair_openings = [
            signed(464.16, 464.19, 175.24, 178.26, side)
            for side in (-1, 1)
        ]
        if deck == 8:
            stair_openings += [
                signed(464.16, 470.15, 175.24, 175.26, side)
                for side in (-1, 1)
            ]
        hall_boundary = hall_boundary.difference(unary_union(stair_openings))
    if not upper:
        # Leave a walk-in mouth at the two ends of each new service corridor.
        mouths=unary_union([LineString([(x,y0),(x,y1)]).buffer(.01)
                            for p in polys(hall) for x in (p.bounds[0],p.bounds[2])
                            for y0,y1 in [(p.bounds[1],p.bounds[3])]])
        hall_boundary=hall_boundary.difference(mouths)
    openings=unary_union(doors)
    wall_runs.extend(dict(segment=seg,band=True,lintel=False) for seg in edges(hall_boundary.difference(openings)))
    wall_runs.extend(dict(segment=seg,band=False,lintel=True) for seg in edges(openings))

    coordinates=sorted({round(x,3) for p in polys(hall) for ring in [p.exterior,*p.interiors] for x,y in ring.coords})
    for lo,hi in zip(coordinates,coordinates[1:]):
        if hi-lo<.04:
            continue
        for tile in polys(hall.intersection(box(lo,-390,hi,390))):
            if tile.area>.08 and abs(tile.area-box(*tile.bounds).area)<.005:
                ceilings.append(tile.bounds)

    lights=[]
    lanes=(-27,0,27) if upper else {12:(-63.5,63.5),13:(-120.5,120.5),14:(-47,47)}[deck]
    for x in range(-800,840,14):
        for y in lanes:
            if hall.contains(Point(x,y)) and hall.boundary.distance(Point(x,y))>1.1:
                lights.append((x,y))
    for x in frames:
        for y in (-21,-11,11,21):
            if hall.contains(Point(x,y)) and hall.boundary.distance(Point(x,y))>1.1:
                lights.append((x,y))

    signs=[]
    for frame,x in enumerate(frames,1):
        # Keep the frame number on both sides of the same junction.
        for offset in (4.7,-4.7,6.7,-6.7,8.7,-8.7,12.7,-12.7,15.7,-15.7):
            if all(hall_boundary.distance(Point(x+offset,side*3))<.001
                   and openings.distance(Point(x+offset,side*3))>1.5
                   and hall.contains(Point(x+offset,side*2.8)) for side in (-1,1)):
                signs.extend(dict(frame=frame,side=side,x=x+offset,y=side*3) for side in (-1,1))
                break
    if not upper:
        for j,p in enumerate(polys(hall),1):
            x0,y0,x1,y1=p.bounds
            sign_y=y1 if y1>0 else y0
            side=1 if sign_y>0 else -1
            for x in (x0+4,x1-4):
                if hall_boundary.distance(Point(x,sign_y))<.002:
                    signs.append(dict(frame=0,side=side,x=x,y=sign_y,zone=j))

    assert room_data and walls_within_slab(wall_runs,slab),deck
    return dict(floor=HEIGHTS[deck],height=334,rooms=room_data,walls=wall_runs,ceilings=ceilings,
                lights=lights,signs=signs,protected_bounds=protected.bounds if upper else [],
                routes=[dict(outline=list(p.exterior.coords),holes=[list(r.coords) for r in p.interiors])
                        for p in polys(hall)])

def walls_within_slab(walls,slab):
    return all(slab.buffer(.04).covers(LineString(r['segment'])) for r in walls)

def main():
    output={str(deck):layout(deck) for deck in HEIGHTS}
    path=DATA/'OrionDeckPackPlacement.json'
    path.write_text(json.dumps(output,separators=(',',':'))+'\n',encoding='utf-8')
    for deck,row in output.items():
        print(deck,len(row['rooms']),len(row['walls']),len(row['signs']),len(row['lights']))

if __name__=='__main__':
    main()

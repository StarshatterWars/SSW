"""Convert the approved Deck 10 plan into wall runs and editable room placements."""
from pathlib import Path
import json

from shapely.geometry import LineString, Point, box
from shapely.ops import unary_union

from RenderOrionDeck10ReplacementPlan import DATA, frames, rooms, slab, walk, pieces

# These are the measured approaches in the Unreal level. Keep their existing
# enclosures, doors and floor thresholds.
protected = unary_union((
    box(110, -39, 129.15, 39),
    box(619.9, -64.1, 641, 64.1),
))
corridor = walk.union(box(614,-3,636,3)).intersection(slab)
corridor = corridor.difference(protected)
height = 3.34
door_half_width = .87
room_rows = []
door_openings = []
walls = []
ceilings = []

def lines(geometry):
    if geometry.geom_type == 'LineString':
        if geometry.length>.025:
            yield geometry
    elif hasattr(geometry,'geoms'):
        for part in geometry.geoms:
            yield from lines(part)

def segments(geometry):
    for line in lines(geometry):
        points=list(line.coords)
        for a,b in zip(points,points[1:]):
            if Point(a).distance(Point(b))>.025:
                yield a,b

def add_walls(geometry, band=False, lintel=False):
    for a,b in segments(geometry):
        walls.append({'segment': [a,b], 'band':band, 'lintel':lintel})

def frame_for(x):
    options=(range(1,6) if x>44 else range(6,8) if x>-379 else range(8,11))
    return min(options,key=lambda f:abs(frames[f-1]-x))

for index,(x,name,side,edge,shape) in enumerate(rooms):
    assert protected.intersection(shape).area < .01,(index,name)
    door = LineString([(x-door_half_width,side*edge),(x+door_half_width,side*edge)])
    assert door.difference(corridor.boundary.buffer(.002)).length < .01,(index,name)
    face=shape.boundary.intersection(corridor.boundary.buffer(.002))
    add_walls(shape.boundary.difference(face))
    door_openings.append(door)
    frame=frame_for(x)
    code=f'D10-F{frame:02d}-{"P" if side<0 else "S"}-{index//2+1:02d}'
    room_rows.append({'code':code,'name':name,'bounds':shape.bounds,'door':[x,side*edge],
                      'side':side})
    ceilings.append(shape.bounds)

corridor_edge=corridor.boundary.difference(protected.buffer(.002))
door_union=unary_union(door_openings)
add_walls(corridor_edge.difference(door_union),band=True)
add_walls(door_union,lintel=True)

# Decompose the corridor into non-overlapping rectangular deckhead panels.
# Keep the wall footprint at diagonal hull edges and leave the adjacent lift
# enclosures to their existing overhead geometry.
coordinates=sorted({round(x,3) for p in pieces(corridor)
                    for ring in [p.exterior,*p.interiors] for x,y in ring.coords})
for x0,x1 in zip(coordinates,coordinates[1:]):
    if x1-x0 < .02:
        continue
    for tile in pieces(corridor.intersection(box(x0,-250,x1,250))):
        if tile.equals_exact(box(*tile.bounds),.001) or abs(tile.area-box(*tile.bounds).area)<.005:
            if tile.area>.08:
                ceilings.append(tile.bounds)

def tile_lights(poly):
    lights=[]
    for x in range(-816,620,8):
        for y in (-39,-26,0,26,39):
            p=Point(x,y)
            if poly.contains(p) and poly.boundary.distance(p)>1.7:
                lights.append((x,y))
    for x in frames:
        for y in (-20,-11,11,20):
            p=Point(x,y)
            if poly.contains(p) and poly.boundary.distance(p)>1.7:
                lights.append((x,y))
    return lights

signs=[]
for frame,x in enumerate(frames,1):
    for side in (-1,1):
        for offset in (4.7,-4.7,6.7,-6.7):
            point=Point(x+offset,side*3)
            if corridor.boundary.distance(point)<.002 and not protected.buffer(2).covers(point):
                assert not any(opening.distance(point)<1.5 for opening in door_openings)
                signs.append({'frame':frame,'side':side,'x':x+offset})
                break
assert len(signs)==20,signs

path=DATA/'OrionD10ApprovedLayout.json'
path.write_text(json.dumps({'height':height,'rooms':room_rows,'walls':walls,'ceilings':ceilings,
                            'lights':tile_lights(corridor),'signs':signs},indent=2)+'\n')
print(f'{len(room_rows)} rooms, {len(walls)} wall runs, {len(ceilings)} ceiling bays and {len(signs)} frame-sign mounts')

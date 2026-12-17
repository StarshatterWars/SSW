"""Complete the two crew platforms to the original Orion pressure hull sections.
Run SurveyOrionSeams in Unreal first. Coordinates below are in ship-local cm.
"""
from pathlib import Path
import json
import shapely as s
from shapely import box
root=Path(__file__).resolve().parents[1]
src=root/'ArtSource/Assets/Orion/Decks'
shell=json.loads((src/'OrionLowerShellSections.json').read_text())
old=json.loads((root/'Saved/Automation/OrionShellTriangles.json').read_text())
for deck,z in [(12,-654.1747139),(13,-2034.1747139)]:
    lines=s.union_all([s.LineString(t) for t in shell[str(deck)]],grid_size=2)
    hull=s.union_all([p for p in s.get_parts(s.polygonize(s.get_parts(lines))) if p.area>1e9])
    assert len(s.get_parts(hull))==2
    # Keep the two main hull sections. Do not floor engine pods or nacelles.
    hull=hull.union(box(4380,-3400,4410,3400))
    floor=s.union_all([s.Polygon([v[:2] for v in t]) for k,a in old.items()
        if k.startswith(f'Orion_D{deck}_') for t in a if all(abs(v[2]-z)<.08 for v in t)],grid_size=.01)
    holes=[s.Polygon(r) for p in s.get_parts(floor) for r in p.interiors]
    holes.extend([box(-42700,-22300,-37900,22300),box(-37900,-3440,-12700,3440),
                  box(69745,-170,70150,170),box(71540,-9370,93300,9370)])
    for side in (-1,1):
        holes.extend([box(11010,side*3800,12190,side*4990),
                      box(-62600,side*13600,-28700,side*38400)])
        for lane in (3183.341179,6366.682357):
            holes.append(box(67550,side*lane-1380,70550,side*lane+1380))
        if deck==12:
            # Two 240 cm wide stair runs and the 260 cm return landing.
            # The intermediate landing is 30 cm below D12, not flush with it.
            holes.append(box(69145,side*9160,70155,side*9720))
            holes.append(box(63620,side*750-165,64025,side*750+165))
        else:
            holes.append(box(13000,side*3400,34500,side*8400))
            floor=floor.union(box(54700,side*7000,66500,side*10700))
    voids=s.union_all(holes)
    target=hull.difference(voids)
    fill=target.difference(floor)
    tris=[t for part in s.get_parts(fill) if part.area>.01
          for t in s.get_parts(s.constrained_delaunay_triangles(part))]
    built=s.union_all(tris)
    assert target.difference(floor.union(built)).area<1
    assert built.intersection(voids).area<1 and built.intersection(floor).area<1
    print(deck,len(tris),round(built.area/1e4),'m2 added',round(target.boundary.intersection(hull.boundary).length/100),'m perimeter')
    faces=[[(x,y,z) for x,y in list(s.orient_polygons(t).exterior.coords)[:-1]] for t in tris]
    (root/f'Saved/Automation/OrionD{deck}Faces.json').write_text(json.dumps(faces))
